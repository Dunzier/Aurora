#include "frame_graph.hpp"

#include <cstdint>
#include <string>
#include <vector>

#include "harness.hpp"

namespace {

using aurora::detail::build_frame_plan;
using aurora::detail::FramePlan;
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

const PlannedBarrier* find_barrier(const PlannedPass& pass, std::uint32_t image) {
    for (const PlannedBarrier& barrier : pass.barriers_before) {
        if (barrier.image == image) {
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
    CHECK_EQ(barrier.image, 0U);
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
    CHECK_EQ(barrier.image, 0U);
    CHECK_EQ(barrier.old_layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    CHECK_EQ(barrier.new_layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    CHECK_EQ(barrier.src_stage, kColorAttachmentStage);
    CHECK_EQ(barrier.src_access, kColorWriteAccess);
    CHECK_EQ(barrier.dst_stage, kColorAttachmentStage);
    CHECK_EQ(barrier.dst_access, kColorWriteAccess);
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
