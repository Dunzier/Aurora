#include "frame_graph.hpp"

#include <cstdint>
#include <string>
#include <vector>

#include "harness.hpp"

namespace {

using aurora::detail::build_frame_plan;
using aurora::detail::execute_frame_graph;
using aurora::detail::FramePlan;
using aurora::detail::GraphImage;
using aurora::detail::GraphPass;
using aurora::detail::ImageDesc;
using aurora::detail::ImageUse;
using aurora::detail::PassDesc;
using aurora::detail::PlannedBarrier;
using aurora::detail::PlannedPass;

constexpr VkPipelineStageFlags2 kColorAttachmentStage =
    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
constexpr VkAccessFlags2 kColorWriteAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
constexpr VkPipelineStageFlags2 kDepthWriteStage =
    VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
constexpr VkAccessFlags2 kDepthWriteAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
constexpr VkPipelineStageFlags2 kFragmentReadStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
constexpr VkAccessFlags2 kSampledReadAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;

ImageUse color_write(std::uint32_t image) {
    return {image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, kColorAttachmentStage,
            kColorWriteAccess};
}

ImageUse depth_write(std::uint32_t image) {
    return {image, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, kDepthWriteStage, kDepthWriteAccess};
}

ImageUse color_read(std::uint32_t image) {
    return {image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, kColorAttachmentStage,
            VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT};
}

ImageUse sampled_read(std::uint32_t image) {
    return {image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, kFragmentReadStage,
            kSampledReadAccess};
}

PassDesc pass(std::string name) {
    PassDesc desc;
    desc.name = std::move(name);
    return desc;
}

// The executor checks the plan before it records anything, so these error
// paths never touch Vulkan and do not need a device.
VkCommandBuffer fake_command_buffer() {
    return reinterpret_cast<VkCommandBuffer>(static_cast<std::uintptr_t>(1));
}

const PlannedBarrier* find_barrier(const PlannedPass& pass, std::uint32_t image_index) {
    for (const PlannedBarrier& barrier : pass.barriers_before) {
        if (barrier.image_index == image_index) {
            return &barrier;
        }
    }
    return nullptr;
}

}  // namespace

AURORA_TEST(frame_plan_keeps_independent_passes_in_declaration_order) {
    const std::vector<ImageDesc> images;
    const std::vector<PassDesc> passes{pass("clear"), pass("shadow"), pass("opaque")};
    FramePlan plan;
    std::string error;
    CHECK(build_frame_plan(images, passes, plan, error));
    CHECK_EQ(plan.passes.size(), std::size_t{3});
    if (plan.passes.size() != 3) {
        return;
    }
    CHECK_STR_EQ(plan.passes[0].name, "clear");
    CHECK_STR_EQ(plan.passes[1].name, "shadow");
    CHECK_STR_EQ(plan.passes[2].name, "opaque");
    CHECK(plan.passes[0].barriers_before.empty());
    CHECK(plan.passes[1].barriers_before.empty());
    CHECK(plan.passes[2].barriers_before.empty());
}

AURORA_TEST(frame_plan_runs_a_writer_before_a_reader_declared_earlier) {
    ImageDesc shadow;
    shadow.name = "shadow";
    shadow.format = VK_FORMAT_D32_SFLOAT;
    shadow.initial_layout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;

    PassDesc opaque = pass("opaque");
    opaque.reads.push_back(sampled_read(0));
    PassDesc shadow_pass = pass("shadow");
    shadow_pass.writes.push_back(depth_write(0));

    const std::vector<ImageDesc> images{shadow};
    const std::vector<PassDesc> passes{opaque, shadow_pass};
    FramePlan plan;
    std::string error;
    CHECK(build_frame_plan(images, passes, plan, error));
    CHECK_EQ(plan.passes.size(), std::size_t{2});
    if (plan.passes.size() != 2) {
        return;
    }
    CHECK_STR_EQ(plan.passes[0].name, "shadow");
    CHECK_STR_EQ(plan.passes[1].name, "opaque");
    CHECK_EQ(plan.passes[0].pass_index, 1U);
    CHECK_EQ(plan.passes[1].pass_index, 0U);
}

AURORA_TEST(frame_plan_barriers_a_read_after_a_write) {
    ImageDesc shadow;
    shadow.name = "shadow";
    shadow.format = VK_FORMAT_D32_SFLOAT;
    shadow.initial_layout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;

    PassDesc opaque = pass("opaque");
    opaque.reads.push_back(sampled_read(0));
    PassDesc shadow_pass = pass("shadow");
    shadow_pass.writes.push_back(depth_write(0));

    const std::vector<ImageDesc> images{shadow};
    const std::vector<PassDesc> passes{opaque, shadow_pass};
    FramePlan plan;
    std::string error;
    CHECK(build_frame_plan(images, passes, plan, error));
    CHECK_EQ(plan.passes.size(), std::size_t{2});
    if (plan.passes.size() != 2) {
        return;
    }
    CHECK(plan.passes[0].barriers_before.empty());
    CHECK_EQ(plan.passes[1].barriers_before.size(), std::size_t{1});
    if (plan.passes[1].barriers_before.size() != 1) {
        return;
    }

    const aurora::detail::PlannedBarrier& barrier = plan.passes[1].barriers_before[0];
    CHECK_EQ(barrier.image_index, 0U);
    CHECK_EQ(barrier.old_layout, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
    CHECK_EQ(barrier.new_layout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    CHECK_EQ(barrier.src_stage, kDepthWriteStage);
    CHECK_EQ(barrier.src_access, kDepthWriteAccess);
    CHECK_EQ(barrier.dst_stage, kFragmentReadStage);
    CHECK_EQ(barrier.dst_access, kSampledReadAccess);
}

AURORA_TEST(frame_plan_barriers_a_write_after_a_write) {
    ImageDesc color;
    color.name = "color";
    color.format = VK_FORMAT_B8G8R8A8_SRGB;
    color.initial_layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    PassDesc clear = pass("clear");
    clear.writes.push_back(color_write(0));
    PassDesc opaque = pass("opaque");
    opaque.writes.push_back(color_write(0));

    const std::vector<ImageDesc> images{color};
    const std::vector<PassDesc> passes{clear, opaque};
    FramePlan plan;
    std::string error;
    CHECK(build_frame_plan(images, passes, plan, error));
    CHECK_EQ(plan.passes.size(), std::size_t{2});
    if (plan.passes.size() != 2) {
        return;
    }
    CHECK_STR_EQ(plan.passes[0].name, "clear");
    CHECK(plan.passes[0].barriers_before.empty());
    CHECK_EQ(plan.passes[1].barriers_before.size(), std::size_t{1});
    if (plan.passes[1].barriers_before.size() != 1) {
        return;
    }

    const aurora::detail::PlannedBarrier& barrier = plan.passes[1].barriers_before[0];
    CHECK_EQ(barrier.image_index, 0U);
    CHECK_EQ(barrier.old_layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    CHECK_EQ(barrier.new_layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    CHECK_EQ(barrier.src_stage, kColorAttachmentStage);
    CHECK_EQ(barrier.src_access, kColorWriteAccess);
    CHECK_EQ(barrier.dst_stage, kColorAttachmentStage);
    CHECK_EQ(barrier.dst_access, kColorWriteAccess);
}

AURORA_TEST(frame_plan_barriers_a_first_use_after_prior_writes) {
    ImageDesc depth;
    depth.name = "depth";
    depth.initial_layout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depth.initial_stage = kDepthWriteStage;
    depth.initial_access = kDepthWriteAccess;

    PassDesc opaque = pass("opaque");
    opaque.writes.push_back(depth_write(0));

    const std::vector<ImageDesc> images{depth};
    const std::vector<PassDesc> passes{opaque};
    FramePlan plan;
    std::string error;
    CHECK(build_frame_plan(images, passes, plan, error));
    CHECK_EQ(plan.passes.size(), std::size_t{1});
    CHECK_EQ(plan.passes[0].barriers_before.size(), std::size_t{1});
    if (plan.passes[0].barriers_before.size() != 1) {
        return;
    }

    const PlannedBarrier& barrier = plan.passes[0].barriers_before[0];
    CHECK_EQ(barrier.image_index, 0U);
    CHECK_EQ(barrier.old_layout, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
    CHECK_EQ(barrier.new_layout, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
    CHECK_EQ(barrier.src_stage, kDepthWriteStage);
    CHECK_EQ(barrier.src_access, kDepthWriteAccess);
    CHECK_EQ(barrier.dst_stage, kDepthWriteStage);
    CHECK_EQ(barrier.dst_access, kDepthWriteAccess);
}

AURORA_TEST(frame_plan_plans_layout_transitions_for_clear_shadow_and_opaque) {
    ImageDesc color;
    color.name = "color";
    color.format = VK_FORMAT_B8G8R8A8_SRGB;
    color.extent = {1280, 720};
    color.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;

    ImageDesc depth;
    depth.name = "depth";
    depth.format = VK_FORMAT_D32_SFLOAT;
    depth.extent = {1280, 720};
    depth.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;

    ImageDesc shadow = depth;
    shadow.name = "shadow";
    shadow.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

    PassDesc clear = pass("clear");
    clear.writes.push_back(color_write(0));
    clear.writes.push_back(depth_write(1));

    PassDesc shadow_pass = pass("shadow");
    shadow_pass.writes.push_back(depth_write(2));

    PassDesc opaque = pass("opaque");
    opaque.reads.push_back(sampled_read(2));
    opaque.writes.push_back(color_write(0));
    opaque.writes.push_back(depth_write(1));

    const std::vector<ImageDesc> images{color, depth, shadow};
    const std::vector<PassDesc> passes{clear, shadow_pass, opaque};
    FramePlan plan;
    std::string error;
    CHECK(build_frame_plan(images, passes, plan, error));
    CHECK_EQ(plan.passes.size(), std::size_t{3});
    if (plan.passes.size() != 3) {
        return;
    }
    CHECK_STR_EQ(plan.passes[0].name, "clear");
    CHECK_STR_EQ(plan.passes[1].name, "shadow");
    CHECK_STR_EQ(plan.passes[2].name, "opaque");

    CHECK_EQ(plan.passes[0].barriers_before.size(), std::size_t{2});
    const PlannedBarrier* color_barrier = find_barrier(plan.passes[0], 0);
    const PlannedBarrier* depth_barrier = find_barrier(plan.passes[0], 1);
    CHECK(color_barrier != nullptr);
    CHECK(depth_barrier != nullptr);
    if (color_barrier != nullptr) {
        CHECK_EQ(color_barrier->old_layout, VK_IMAGE_LAYOUT_UNDEFINED);
        CHECK_EQ(color_barrier->new_layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        CHECK_EQ(color_barrier->src_stage, VK_PIPELINE_STAGE_2_NONE);
        CHECK_EQ(color_barrier->src_access, VK_ACCESS_2_NONE);
        CHECK_EQ(color_barrier->dst_stage, kColorAttachmentStage);
        CHECK_EQ(color_barrier->dst_access, kColorWriteAccess);
    }
    if (depth_barrier != nullptr) {
        CHECK_EQ(depth_barrier->old_layout, VK_IMAGE_LAYOUT_UNDEFINED);
        CHECK_EQ(depth_barrier->new_layout, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
        CHECK_EQ(depth_barrier->src_stage, VK_PIPELINE_STAGE_2_NONE);
        CHECK_EQ(depth_barrier->src_access, VK_ACCESS_2_NONE);
        CHECK_EQ(depth_barrier->dst_stage, kDepthWriteStage);
        CHECK_EQ(depth_barrier->dst_access, kDepthWriteAccess);
    }

    CHECK_EQ(plan.passes[1].barriers_before.size(), std::size_t{1});
    const PlannedBarrier* shadow_barrier = find_barrier(plan.passes[1], 2);
    CHECK(shadow_barrier != nullptr);
    if (shadow_barrier != nullptr) {
        CHECK_EQ(shadow_barrier->old_layout, VK_IMAGE_LAYOUT_UNDEFINED);
        CHECK_EQ(shadow_barrier->new_layout, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
        CHECK_EQ(shadow_barrier->src_stage, VK_PIPELINE_STAGE_2_NONE);
        CHECK_EQ(shadow_barrier->src_access, VK_ACCESS_2_NONE);
        CHECK_EQ(shadow_barrier->dst_stage, kDepthWriteStage);
        CHECK_EQ(shadow_barrier->dst_access, kDepthWriteAccess);
    }

    CHECK_EQ(plan.passes[2].barriers_before.size(), std::size_t{3});
    const PlannedBarrier* color_write_barrier = find_barrier(plan.passes[2], 0);
    const PlannedBarrier* depth_write_barrier = find_barrier(plan.passes[2], 1);
    const PlannedBarrier* sampled_barrier = find_barrier(plan.passes[2], 2);
    CHECK(color_write_barrier != nullptr);
    CHECK(depth_write_barrier != nullptr);
    CHECK(sampled_barrier != nullptr);
    if (color_write_barrier != nullptr) {
        CHECK_EQ(color_write_barrier->old_layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        CHECK_EQ(color_write_barrier->new_layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        CHECK_EQ(color_write_barrier->src_stage, kColorAttachmentStage);
        CHECK_EQ(color_write_barrier->src_access, kColorWriteAccess);
        CHECK_EQ(color_write_barrier->dst_stage, kColorAttachmentStage);
        CHECK_EQ(color_write_barrier->dst_access, kColorWriteAccess);
    }
    if (depth_write_barrier != nullptr) {
        CHECK_EQ(depth_write_barrier->old_layout, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
        CHECK_EQ(depth_write_barrier->new_layout, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
        CHECK_EQ(depth_write_barrier->src_stage, kDepthWriteStage);
        CHECK_EQ(depth_write_barrier->src_access, kDepthWriteAccess);
        CHECK_EQ(depth_write_barrier->dst_stage, kDepthWriteStage);
        CHECK_EQ(depth_write_barrier->dst_access, kDepthWriteAccess);
    }
    if (sampled_barrier != nullptr) {
        CHECK_EQ(sampled_barrier->old_layout, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
        CHECK_EQ(sampled_barrier->new_layout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        CHECK_EQ(sampled_barrier->src_stage, kDepthWriteStage);
        CHECK_EQ(sampled_barrier->src_access, kDepthWriteAccess);
        CHECK_EQ(sampled_barrier->dst_stage, kFragmentReadStage);
        CHECK_EQ(sampled_barrier->dst_access, kSampledReadAccess);
    }
}

AURORA_TEST(frame_plan_orders_tonemap_after_opaque_and_transitions_the_hdr_target) {
    ImageDesc swapchain;
    swapchain.name = "swapchain";
    swapchain.format = VK_FORMAT_B8G8R8A8_SRGB;
    swapchain.extent = {1280, 720};
    swapchain.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;

    ImageDesc hdr;
    hdr.name = "hdr";
    hdr.format = VK_FORMAT_R16G16B16A16_SFLOAT;
    hdr.extent = {1280, 720};
    hdr.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    // A previous frame left the target readable by the tone-mapping pass.
    hdr.initial_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    hdr.initial_stage = kFragmentReadStage;
    hdr.initial_access = kSampledReadAccess;

    ImageDesc depth;
    depth.name = "depth";
    depth.format = VK_FORMAT_D32_SFLOAT;
    depth.extent = {1280, 720};
    depth.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;

    ImageDesc shadow = depth;
    shadow.name = "shadow";
    shadow.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

    // Declaration order is reversed; the planner derives the pass order from
    // the HDR target's write in opaque and read in tonemap.
    PassDesc tonemap = pass("tonemap");
    tonemap.reads.push_back(sampled_read(1));
    tonemap.writes.push_back(color_write(0));

    PassDesc opaque = pass("opaque");
    opaque.reads.push_back(sampled_read(3));
    opaque.writes.push_back(color_write(1));
    opaque.writes.push_back(depth_write(2));

    PassDesc shadow_pass = pass("shadow");
    shadow_pass.writes.push_back(depth_write(3));

    const std::vector<ImageDesc> images{swapchain, hdr, depth, shadow};
    const std::vector<PassDesc> passes{tonemap, opaque, shadow_pass};
    FramePlan plan;
    std::string error;
    CHECK(build_frame_plan(images, passes, plan, error));
    CHECK_EQ(plan.passes.size(), std::size_t{3});
    if (plan.passes.size() != 3) {
        return;
    }
    CHECK_STR_EQ(plan.passes[0].name, "shadow");
    CHECK_STR_EQ(plan.passes[1].name, "opaque");
    CHECK_STR_EQ(plan.passes[2].name, "tonemap");

    // The opaque pass waits for the previous frame's tone-map read, then the
    // tone-map pass waits for the opaque write.
    const PlannedBarrier* hdr_before_opaque = find_barrier(plan.passes[1], 1);
    const PlannedBarrier* hdr_before_tonemap = find_barrier(plan.passes[2], 1);
    const PlannedBarrier* swapchain_before_tonemap = find_barrier(plan.passes[2], 0);
    CHECK(hdr_before_opaque != nullptr);
    CHECK(hdr_before_tonemap != nullptr);
    CHECK(swapchain_before_tonemap != nullptr);
    if (hdr_before_opaque != nullptr) {
        CHECK_EQ(hdr_before_opaque->old_layout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        CHECK_EQ(hdr_before_opaque->new_layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        CHECK_EQ(hdr_before_opaque->src_stage, kFragmentReadStage);
        CHECK_EQ(hdr_before_opaque->src_access, kSampledReadAccess);
        CHECK_EQ(hdr_before_opaque->dst_stage, kColorAttachmentStage);
        CHECK_EQ(hdr_before_opaque->dst_access, kColorWriteAccess);
    }
    if (hdr_before_tonemap != nullptr) {
        CHECK_EQ(hdr_before_tonemap->old_layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        CHECK_EQ(hdr_before_tonemap->new_layout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        CHECK_EQ(hdr_before_tonemap->src_stage, kColorAttachmentStage);
        CHECK_EQ(hdr_before_tonemap->src_access, kColorWriteAccess);
        CHECK_EQ(hdr_before_tonemap->dst_stage, kFragmentReadStage);
        CHECK_EQ(hdr_before_tonemap->dst_access, kSampledReadAccess);
    }
    if (swapchain_before_tonemap != nullptr) {
        CHECK_EQ(swapchain_before_tonemap->old_layout, VK_IMAGE_LAYOUT_UNDEFINED);
        CHECK_EQ(swapchain_before_tonemap->new_layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        CHECK_EQ(swapchain_before_tonemap->dst_stage, kColorAttachmentStage);
        CHECK_EQ(swapchain_before_tonemap->dst_access, kColorWriteAccess);
    }
}

AURORA_TEST(frame_plan_orders_bloom_between_the_scene_and_tone_mapping) {
    ImageDesc swapchain;
    swapchain.name = "swapchain";
    swapchain.format = VK_FORMAT_B8G8R8A8_SRGB;
    swapchain.extent = {1280, 720};
    swapchain.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;

    ImageDesc hdr;
    hdr.name = "hdr";
    hdr.format = VK_FORMAT_R16G16B16A16_SFLOAT;
    hdr.extent = {1280, 720};
    hdr.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

    ImageDesc bloom;
    bloom.name = "bloom";
    bloom.format = VK_FORMAT_R16G16B16A16_SFLOAT;
    bloom.extent = {640, 360};
    bloom.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

    PassDesc opaque = pass("opaque");
    opaque.writes.push_back(color_write(1));

    // The bloom pass reads the resolved scene image and writes the
    // half-resolution result tone mapping adds.
    PassDesc bloom_pass = pass("bloom");
    bloom_pass.reads.push_back(sampled_read(1));
    bloom_pass.writes.push_back(color_write(2));

    PassDesc tonemap = pass("tonemap");
    tonemap.reads.push_back(sampled_read(1));
    tonemap.reads.push_back(sampled_read(2));
    tonemap.writes.push_back(color_write(0));

    const std::vector<ImageDesc> images{swapchain, hdr, bloom};
    const std::vector<PassDesc> passes{opaque, bloom_pass, tonemap};
    FramePlan plan;
    std::string error;
    CHECK(build_frame_plan(images, passes, plan, error));
    CHECK_EQ(plan.passes.size(), std::size_t{3});
    if (plan.passes.size() != 3) {
        return;
    }
    CHECK_STR_EQ(plan.passes[0].name, "opaque");
    CHECK_STR_EQ(plan.passes[1].name, "bloom");
    CHECK_STR_EQ(plan.passes[2].name, "tonemap");

    // Bloom waits for the opaque write and transitions its own target to a
    // colour attachment.
    const PlannedBarrier* hdr_before_bloom = find_barrier(plan.passes[1], 1);
    const PlannedBarrier* bloom_before_bloom = find_barrier(plan.passes[1], 2);
    CHECK(hdr_before_bloom != nullptr);
    CHECK(bloom_before_bloom != nullptr);
    if (hdr_before_bloom != nullptr) {
        CHECK_EQ(hdr_before_bloom->old_layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        CHECK_EQ(hdr_before_bloom->new_layout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        CHECK_EQ(hdr_before_bloom->src_stage, kColorAttachmentStage);
        CHECK_EQ(hdr_before_bloom->src_access, kColorWriteAccess);
        CHECK_EQ(hdr_before_bloom->dst_stage, kFragmentReadStage);
        CHECK_EQ(hdr_before_bloom->dst_access, kSampledReadAccess);
    }
    if (bloom_before_bloom != nullptr) {
        CHECK_EQ(bloom_before_bloom->old_layout, VK_IMAGE_LAYOUT_UNDEFINED);
        CHECK_EQ(bloom_before_bloom->new_layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        CHECK_EQ(bloom_before_bloom->dst_stage, kColorAttachmentStage);
        CHECK_EQ(bloom_before_bloom->dst_access, kColorWriteAccess);
    }

    // Tone mapping waits for the bloom write and the swapchain transition; the
    // HDR read after bloom's read needs no barrier. The bloom image becomes
    // shader-readable.
    const PlannedBarrier* hdr_before_tonemap = find_barrier(plan.passes[2], 1);
    const PlannedBarrier* bloom_before_tonemap = find_barrier(plan.passes[2], 2);
    const PlannedBarrier* swapchain_before_tonemap = find_barrier(plan.passes[2], 0);
    CHECK(hdr_before_tonemap == nullptr);
    CHECK(bloom_before_tonemap != nullptr);
    CHECK(swapchain_before_tonemap != nullptr);
    if (bloom_before_tonemap != nullptr) {
        CHECK_EQ(bloom_before_tonemap->old_layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        CHECK_EQ(bloom_before_tonemap->new_layout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        CHECK_EQ(bloom_before_tonemap->src_stage, kColorAttachmentStage);
        CHECK_EQ(bloom_before_tonemap->src_access, kColorWriteAccess);
        CHECK_EQ(bloom_before_tonemap->dst_stage, kFragmentReadStage);
        CHECK_EQ(bloom_before_tonemap->dst_access, kSampledReadAccess);
    }
}

AURORA_TEST(frame_plan_orders_skybox_before_opaque_and_transitions_the_hdr_target) {
    ImageDesc swapchain;
    swapchain.name = "swapchain";
    swapchain.format = VK_FORMAT_B8G8R8A8_SRGB;
    swapchain.extent = {1280, 720};
    swapchain.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;

    ImageDesc hdr;
    hdr.name = "hdr";
    hdr.format = VK_FORMAT_R16G16B16A16_SFLOAT;
    hdr.extent = {1280, 720};
    hdr.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    // A previous frame left the target readable by the tone-mapping pass.
    hdr.initial_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    hdr.initial_stage = kFragmentReadStage;
    hdr.initial_access = kSampledReadAccess;

    ImageDesc depth;
    depth.name = "depth";
    depth.format = VK_FORMAT_D32_SFLOAT;
    depth.extent = {1280, 720};
    depth.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    depth.initial_layout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;

    ImageDesc shadow = depth;
    shadow.name = "shadow";
    shadow.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

    // The skybox and opaque passes both write the HDR target; the writer order
    // is their declaration order, so the background is painted before the
    // scene. The skybox's depth use is a write so it cannot be ordered after
    // the opaque pass by a read dependency.
    PassDesc shadow_pass = pass("shadow");
    shadow_pass.writes.push_back(depth_write(3));

    PassDesc skybox = pass("skybox");
    skybox.writes.push_back(color_write(1));
    skybox.writes.push_back(depth_write(2));

    PassDesc opaque = pass("opaque");
    opaque.reads.push_back(sampled_read(3));
    opaque.writes.push_back(color_write(1));
    opaque.writes.push_back(depth_write(2));

    PassDesc tonemap = pass("tonemap");
    tonemap.reads.push_back(sampled_read(1));
    tonemap.writes.push_back(color_write(0));

    const std::vector<ImageDesc> images{swapchain, hdr, depth, shadow};
    const std::vector<PassDesc> passes{shadow_pass, skybox, opaque, tonemap};
    FramePlan plan;
    std::string error;
    CHECK(build_frame_plan(images, passes, plan, error));
    CHECK_EQ(plan.passes.size(), std::size_t{4});
    if (plan.passes.size() != 4) {
        return;
    }
    CHECK_STR_EQ(plan.passes[0].name, "shadow");
    CHECK_STR_EQ(plan.passes[1].name, "skybox");
    CHECK_STR_EQ(plan.passes[2].name, "opaque");
    CHECK_STR_EQ(plan.passes[3].name, "tonemap");

    // The skybox waits for the previous frame's tone-map read; the opaque pass
    // then waits for the skybox write so it can load the painted background.
    const PlannedBarrier* hdr_before_skybox = find_barrier(plan.passes[1], 1);
    const PlannedBarrier* hdr_before_opaque = find_barrier(plan.passes[2], 1);
    const PlannedBarrier* depth_before_opaque = find_barrier(plan.passes[2], 2);
    const PlannedBarrier* hdr_before_tonemap = find_barrier(plan.passes[3], 1);
    CHECK(hdr_before_skybox != nullptr);
    CHECK(hdr_before_opaque != nullptr);
    CHECK(depth_before_opaque != nullptr);
    CHECK(hdr_before_tonemap != nullptr);
    if (hdr_before_skybox != nullptr) {
        CHECK_EQ(hdr_before_skybox->old_layout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        CHECK_EQ(hdr_before_skybox->new_layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        CHECK_EQ(hdr_before_skybox->src_stage, kFragmentReadStage);
        CHECK_EQ(hdr_before_skybox->src_access, kSampledReadAccess);
        CHECK_EQ(hdr_before_skybox->dst_stage, kColorAttachmentStage);
        CHECK_EQ(hdr_before_skybox->dst_access, kColorWriteAccess);
    }
    if (hdr_before_opaque != nullptr) {
        CHECK_EQ(hdr_before_opaque->old_layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        CHECK_EQ(hdr_before_opaque->new_layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        CHECK_EQ(hdr_before_opaque->src_stage, kColorAttachmentStage);
        CHECK_EQ(hdr_before_opaque->src_access, kColorWriteAccess);
        CHECK_EQ(hdr_before_opaque->dst_stage, kColorAttachmentStage);
        CHECK_EQ(hdr_before_opaque->dst_access, kColorWriteAccess);
    }
    if (depth_before_opaque != nullptr) {
        CHECK_EQ(depth_before_opaque->old_layout, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
        CHECK_EQ(depth_before_opaque->new_layout, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
        CHECK_EQ(depth_before_opaque->src_stage, kDepthWriteStage);
        CHECK_EQ(depth_before_opaque->src_access, kDepthWriteAccess);
    }
    if (hdr_before_tonemap != nullptr) {
        CHECK_EQ(hdr_before_tonemap->old_layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        CHECK_EQ(hdr_before_tonemap->new_layout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        CHECK_EQ(hdr_before_tonemap->src_stage, kColorAttachmentStage);
        CHECK_EQ(hdr_before_tonemap->dst_stage, kFragmentReadStage);
        CHECK_EQ(hdr_before_tonemap->dst_access, kSampledReadAccess);
    }
}

AURORA_TEST(frame_plan_rejects_an_undeclared_image) {
    PassDesc opaque = pass("opaque");
    opaque.reads.push_back(sampled_read(0));

    const std::vector<ImageDesc> images;
    const std::vector<PassDesc> passes{opaque};
    FramePlan plan;
    std::string error;
    CHECK(!build_frame_plan(images, passes, plan, error));
    CHECK(error.find("undeclared image") != std::string::npos);
    CHECK(plan.passes.empty());
}

AURORA_TEST(frame_plan_rejects_one_image_used_with_two_layouts_in_a_pass) {
    ImageDesc color;
    color.name = "color";
    color.initial_layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    PassDesc clear = pass("clear");
    clear.writes.push_back(color_write(0));
    PassDesc opaque = pass("opaque");
    opaque.reads.push_back(sampled_read(0));
    opaque.writes.push_back(color_write(0));

    const std::vector<ImageDesc> images{color};
    const std::vector<PassDesc> passes{clear, opaque};
    FramePlan plan;
    std::string error;
    CHECK(!build_frame_plan(images, passes, plan, error));
    CHECK(error.find("conflicting layouts") != std::string::npos);
    CHECK(plan.passes.empty());
}

AURORA_TEST(frame_plan_rejects_a_dependency_cycle) {
    ImageDesc left;
    left.name = "left";
    left.initial_layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ImageDesc right = left;
    right.name = "right";

    PassDesc first = pass("first");
    first.writes.push_back(color_write(0));
    first.reads.push_back(sampled_read(1));
    PassDesc second = pass("second");
    second.writes.push_back(color_write(1));
    second.reads.push_back(sampled_read(0));

    const std::vector<ImageDesc> images{left, right};
    const std::vector<PassDesc> passes{first, second};
    FramePlan plan;
    std::string error;
    CHECK(!build_frame_plan(images, passes, plan, error));
    CHECK(error.find("dependency cycle") != std::string::npos);
    CHECK(plan.passes.empty());
}

AURORA_TEST(frame_plan_orders_a_chain_of_dependencies) {
    ImageDesc shadow;
    shadow.name = "shadow";
    shadow.initial_layout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;

    ImageDesc color;
    color.name = "color";
    color.initial_layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    PassDesc consume = pass("consume");
    consume.reads.push_back(sampled_read(1));
    PassDesc middle = pass("middle");
    middle.reads.push_back(sampled_read(0));
    middle.writes.push_back(color_write(1));
    PassDesc produce = pass("produce");
    produce.writes.push_back(depth_write(0));

    const std::vector<ImageDesc> images{shadow, color};
    const std::vector<PassDesc> passes{consume, middle, produce};
    FramePlan plan;
    std::string error;
    CHECK(build_frame_plan(images, passes, plan, error));
    CHECK_EQ(plan.passes.size(), std::size_t{3});
    if (plan.passes.size() != 3) {
        return;
    }
    CHECK_STR_EQ(plan.passes[0].name, "produce");
    CHECK_STR_EQ(plan.passes[1].name, "middle");
    CHECK_STR_EQ(plan.passes[2].name, "consume");
}

AURORA_TEST(frame_plan_orders_read_modify_write_passes_without_a_cycle) {
    ImageDesc color;
    color.name = "color";
    color.initial_layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    // Each pass loads and stores the attachment. The read is part of the same
    // use as the write, so declaration order is the only constraint.
    PassDesc first = pass("first");
    first.reads.push_back(color_read(0));
    first.writes.push_back(color_write(0));
    PassDesc second = pass("second");
    second.reads.push_back(color_read(0));
    second.writes.push_back(color_write(0));
    PassDesc third = pass("third");
    third.writes.push_back(color_write(0));

    const std::vector<ImageDesc> images{color};
    const std::vector<PassDesc> passes{first, second, third};
    FramePlan plan;
    std::string error;
    CHECK(build_frame_plan(images, passes, plan, error));
    CHECK_EQ(plan.passes.size(), std::size_t{3});
    if (plan.passes.size() != 3) {
        return;
    }
    CHECK_STR_EQ(plan.passes[0].name, "first");
    CHECK_STR_EQ(plan.passes[1].name, "second");
    CHECK_STR_EQ(plan.passes[2].name, "third");
    CHECK(plan.passes[0].barriers_before.empty());
    CHECK_EQ(plan.passes[1].barriers_before.size(), std::size_t{1});
    CHECK_EQ(plan.passes[2].barriers_before.size(), std::size_t{1});
}

AURORA_TEST(frame_graph_executor_maps_a_planned_barrier_to_synchronization2) {
    const auto fake_image = reinterpret_cast<VkImage>(static_cast<std::uintptr_t>(0x1234));
    aurora::detail::GraphImage image;
    image.image = fake_image;
    image.aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
    image.layer_count = 4;

    aurora::detail::PlannedBarrier planned;
    planned.image_index = 0;
    planned.old_layout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    planned.new_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    planned.src_stage = kDepthWriteStage;
    planned.src_access = kDepthWriteAccess;
    planned.dst_stage = kFragmentReadStage;
    planned.dst_access = kSampledReadAccess;

    const VkImageMemoryBarrier2 barrier = aurora::detail::to_vulkan_barrier(planned, image);
    CHECK_EQ(barrier.sType, VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2);
    CHECK(barrier.image == fake_image);
    CHECK_EQ(barrier.oldLayout, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
    CHECK_EQ(barrier.newLayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    CHECK_EQ(barrier.srcStageMask, kDepthWriteStage);
    CHECK_EQ(barrier.srcAccessMask, kDepthWriteAccess);
    CHECK_EQ(barrier.dstStageMask, kFragmentReadStage);
    CHECK_EQ(barrier.dstAccessMask, kSampledReadAccess);
    CHECK_EQ(barrier.srcQueueFamilyIndex, VK_QUEUE_FAMILY_IGNORED);
    CHECK_EQ(barrier.dstQueueFamilyIndex, VK_QUEUE_FAMILY_IGNORED);
    CHECK_EQ(barrier.subresourceRange.aspectMask,
             static_cast<VkImageAspectFlags>(VK_IMAGE_ASPECT_DEPTH_BIT));
    CHECK_EQ(barrier.subresourceRange.baseMipLevel, 0U);
    CHECK_EQ(barrier.subresourceRange.levelCount, 1U);
    CHECK_EQ(barrier.subresourceRange.baseArrayLayer, 0U);
    CHECK_EQ(barrier.subresourceRange.layerCount, 4U);
}

AURORA_TEST(frame_graph_executor_barriers_cover_the_image_layer_count) {
    aurora::detail::GraphImage image;
    image.aspect = VK_IMAGE_ASPECT_DEPTH_BIT;

    aurora::detail::PlannedBarrier planned;
    planned.image_index = 0;
    planned.old_layout = VK_IMAGE_LAYOUT_UNDEFINED;
    planned.new_layout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;

    const VkImageMemoryBarrier2 single = aurora::detail::to_vulkan_barrier(planned, image);
    CHECK_EQ(single.subresourceRange.layerCount, 1U);

    image.layer_count = 8;
    const VkImageMemoryBarrier2 array = aurora::detail::to_vulkan_barrier(planned, image);
    CHECK_EQ(array.subresourceRange.layerCount, 8U);
}

AURORA_TEST(frame_plan_runs_a_reader_after_every_writer_of_its_image) {
    ImageDesc color;
    color.name = "color";
    color.initial_layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    PassDesc first = pass("first");
    first.writes.push_back(color_write(0));
    PassDesc read = pass("read");
    read.reads.push_back(sampled_read(0));
    PassDesc last = pass("last");
    last.writes.push_back(color_write(0));

    const std::vector<ImageDesc> images{color};
    const std::vector<PassDesc> passes{first, read, last};
    FramePlan plan;
    std::string error;
    CHECK(build_frame_plan(images, passes, plan, error));
    CHECK_EQ(plan.passes.size(), std::size_t{3});
    if (plan.passes.size() != 3) {
        return;
    }
    CHECK_STR_EQ(plan.passes[0].name, "first");
    CHECK_STR_EQ(plan.passes[1].name, "last");
    CHECK_STR_EQ(plan.passes[2].name, "read");
}

AURORA_TEST(frame_graph_executor_rejects_a_plan_with_an_undeclared_pass) {
    PlannedPass planned;
    planned.pass_index = 1;
    planned.name = "missing";
    FramePlan plan;
    plan.passes.push_back(planned);

    const std::vector<GraphPass> passes(1);
    std::vector<GraphImage> images(1);
    std::string error;
    CHECK(!execute_frame_graph(fake_command_buffer(), plan, passes, images, {16, 16}, error));
    CHECK(error.find("undeclared pass") != std::string::npos);
}

AURORA_TEST(frame_graph_executor_rejects_a_plan_with_an_undeclared_image) {
    PlannedPass planned;
    planned.pass_index = 0;
    planned.name = "clear";
    PlannedBarrier barrier;
    barrier.image_index = 1;
    planned.barriers_before.push_back(barrier);
    FramePlan plan;
    plan.passes.push_back(planned);

    const std::vector<GraphPass> passes(1);
    std::vector<GraphImage> images(1);
    std::string error;
    CHECK(!execute_frame_graph(fake_command_buffer(), plan, passes, images, {16, 16}, error));
    CHECK(error.find("undeclared image") != std::string::npos);
}

AURORA_TEST(frame_graph_executor_requires_a_command_buffer) {
    const FramePlan plan;
    const std::vector<GraphPass> passes;
    std::vector<GraphImage> images;
    std::string error;
    CHECK(!execute_frame_graph(VK_NULL_HANDLE, plan, passes, images, {16, 16}, error));
    CHECK(!error.empty());
}
