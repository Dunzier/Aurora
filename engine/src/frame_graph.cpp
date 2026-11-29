#include "frame_graph.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <queue>
#include <vector>

#include "vulkan_common.hpp"

namespace aurora::detail {
namespace {

bool uses_image(const std::vector<ImageUse>& uses, std::uint32_t image) {
    return std::any_of(uses.begin(), uses.end(),
                       [image](const ImageUse& use) { return use.image == image; });
}

// Checks that every declared use refers to an image that exists and wants a
// real layout; a plan built from anything else would emit invalid barriers.
bool validate_uses(std::span<const ImageDesc> images, std::span<const PassDesc> passes,
                   std::string& error) {
    for (const PassDesc& pass : passes) {
        const auto check = [&](const ImageUse& use) {
            if (use.image >= images.size()) {
                error = "pass '" + pass.name + "' uses undeclared image index " +
                        std::to_string(use.image);
                return false;
            }
            if (use.layout == VK_IMAGE_LAYOUT_UNDEFINED) {
                error = "pass '" + pass.name + "' uses image '" + images[use.image].name +
                        "' with an undefined layout";
                return false;
            }
            return true;
        };
        if (!std::all_of(pass.reads.begin(), pass.reads.end(), check) ||
            !std::all_of(pass.writes.begin(), pass.writes.end(), check)) {
            return false;
        }
    }
    return true;
}

// Derives execution order: writers of an image precede its readers, writers
// keep their declaration order, and a stable topological sort keeps the
// declaration order wherever dependencies allow.
bool order_passes(std::span<const ImageDesc> images, std::span<const PassDesc> passes,
                  std::vector<std::uint32_t>& order, std::string& error) {
    const std::size_t count = passes.size();
    std::vector<std::vector<bool>> edges(count, std::vector<bool>(count, false));
    const auto add_edge = [&edges](std::size_t before, std::size_t after) {
        if (before != after) {
            edges[before][after] = true;
        }
    };

    for (std::size_t image = 0; image < images.size(); ++image) {
        const auto image_index = static_cast<std::uint32_t>(image);
        std::vector<std::size_t> writers;
        std::vector<std::size_t> readers;
        for (std::size_t pass = 0; pass < count; ++pass) {
            // A read-modify-write pass depends on the image through its write;
            // counting it as a reader too would order it after itself.
            if (uses_image(passes[pass].writes, image_index)) {
                writers.push_back(pass);
            } else if (uses_image(passes[pass].reads, image_index)) {
                readers.push_back(pass);
            }
        }
        for (const std::size_t writer : writers) {
            for (const std::size_t reader : readers) {
                add_edge(writer, reader);
            }
        }
        for (std::size_t index = 1; index < writers.size(); ++index) {
            add_edge(writers[index - 1], writers[index]);
        }
    }

    std::vector<std::size_t> indegree(count, 0);
    for (std::size_t before = 0; before < count; ++before) {
        for (std::size_t after = 0; after < count; ++after) {
            if (edges[before][after]) {
                ++indegree[after];
            }
        }
    }

    std::priority_queue<std::size_t, std::vector<std::size_t>, std::greater<>> ready;
    for (std::size_t pass = 0; pass < count; ++pass) {
        if (indegree[pass] == 0) {
            ready.push(pass);
        }
    }

    order.clear();
    while (!ready.empty()) {
        const std::size_t pass = ready.top();
        ready.pop();
        order.push_back(static_cast<std::uint32_t>(pass));
        for (std::size_t next = 0; next < count; ++next) {
            if (!edges[pass][next]) {
                continue;
            }
            --indegree[next];
            if (indegree[next] == 0) {
                ready.push(next);
            }
        }
    }

    if (order.size() != count) {
        error = "the frame graph declarations form a dependency cycle";
        return false;
    }
    return true;
}

// The image state after the passes planned so far.
struct ImageState {
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkPipelineStageFlags2 stage = 0;
    VkAccessFlags2 access = 0;
    bool has_prior_use = false;
    bool written = false;
};

// A pass's uses of one image, with reads and writes merged. The executor
// emits one barrier per image before the pass, so two uses of the same image
// must agree on the layout they need.
struct MergedUse {
    std::uint32_t image = 0;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkPipelineStageFlags2 stage = 0;
    VkAccessFlags2 access = 0;
    bool writes = false;
};

bool merge_use(std::vector<MergedUse>& uses, const ImageUse& use, bool writes,
               std::span<const ImageDesc> images, const PassDesc& pass, std::string& error) {
    const auto existing = std::find_if(uses.begin(), uses.end(), [&use](const MergedUse& merged) {
        return merged.image == use.image;
    });
    if (existing == uses.end()) {
        uses.push_back({use.image, use.layout, use.stage, use.access, writes});
        return true;
    }
    if (existing->layout != use.layout) {
        error = "pass '" + pass.name + "' uses image '" + images[use.image].name +
                "' with conflicting layouts";
        return false;
    }
    existing->stage |= use.stage;
    existing->access |= use.access;
    existing->writes = existing->writes || writes;
    return true;
}

// Plans each pass's barriers in execution order: transition the layout, make a
// prior write visible to a read or a later write, and order a write after an
// earlier read. Read-after-read with no layout change needs nothing.
bool plan_barriers(std::span<const ImageDesc> images, std::span<const PassDesc> passes,
                   std::span<const std::uint32_t> order, FramePlan& plan, std::string& error) {
    std::vector<ImageState> states(images.size());
    for (std::size_t index = 0; index < images.size(); ++index) {
        states[index].layout = images[index].initial_layout;
        states[index].stage = images[index].initial_stage;
        states[index].access = images[index].initial_access;
    }

    for (const std::uint32_t index : order) {
        const PassDesc& pass = passes[index];
        std::vector<MergedUse> uses;
        for (const ImageUse& use : pass.reads) {
            if (!merge_use(uses, use, false, images, pass, error)) {
                return false;
            }
        }
        for (const ImageUse& use : pass.writes) {
            if (!merge_use(uses, use, true, images, pass, error)) {
                return false;
            }
        }
        std::sort(uses.begin(), uses.end(), [](const MergedUse& left, const MergedUse& right) {
            return left.image < right.image;
        });

        PlannedPass planned;
        planned.pass_index = index;
        planned.name = pass.name;
        for (const MergedUse& use : uses) {
            ImageState& state = states[use.image];
            const bool transition = state.layout != use.layout;
            const bool hazard = state.has_prior_use && (state.written || use.writes);
            // A persistent image may carry writes from an earlier submission.
            // Synchronize the first use with them even when the layout matches.
            const bool prior_submission_write = !state.has_prior_use && state.access != 0;
            if (transition || hazard || prior_submission_write) {
                PlannedBarrier barrier;
                barrier.image_index = use.image;
                barrier.old_layout = state.layout;
                barrier.new_layout = use.layout;
                barrier.src_stage = state.stage;
                barrier.src_access =
                    state.has_prior_use ? (state.written ? state.access : 0) : state.access;
                barrier.dst_stage = use.stage;
                barrier.dst_access = use.access;
                planned.barriers_before.push_back(barrier);
            }
            state.layout = use.layout;
            state.stage = use.stage;
            state.access = use.access;
            state.has_prior_use = true;
            state.written = use.writes;
        }
        plan.passes.push_back(std::move(planned));
    }
    return true;
}

}  // namespace

bool build_frame_plan(std::span<const ImageDesc> images, std::span<const PassDesc> passes,
                      FramePlan& plan, std::string& error) {
    plan = {};
    error.clear();
    if (!validate_uses(images, passes, error)) {
        return false;
    }

    std::vector<std::uint32_t> order;
    if (!order_passes(images, passes, order, error)) {
        return false;
    }
    if (!plan_barriers(images, passes, order, plan, error)) {
        plan = {};
        return false;
    }
    return true;
}

VkImageMemoryBarrier2 to_vulkan_barrier(const PlannedBarrier& planned,
                                        const GraphImage& image) noexcept {
    VkImageMemoryBarrier2 barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    barrier.srcStageMask = planned.src_stage;
    barrier.srcAccessMask = planned.src_access;
    barrier.dstStageMask = planned.dst_stage;
    barrier.dstAccessMask = planned.dst_access;
    barrier.oldLayout = planned.old_layout;
    barrier.newLayout = planned.new_layout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image.image;
    barrier.subresourceRange.aspectMask = image.aspect;
    barrier.subresourceRange.baseMipLevel = 0;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.baseArrayLayer = 0;
    barrier.subresourceRange.layerCount = image.layer_count;
    return barrier;
}

void record_barriers(VkCommandBuffer command_buffer, std::span<const PlannedBarrier> barriers,
                     std::span<const GraphImage> images) {
    if (barriers.empty()) {
        return;
    }
    std::vector<VkImageMemoryBarrier2> vulkan_barriers;
    vulkan_barriers.reserve(barriers.size());
    for (const PlannedBarrier& barrier : barriers) {
        vulkan_barriers.push_back(to_vulkan_barrier(barrier, images[barrier.image_index]));
    }

    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.imageMemoryBarrierCount = static_cast<std::uint32_t>(vulkan_barriers.size());
    dependency.pImageMemoryBarriers = vulkan_barriers.data();
    vkCmdPipelineBarrier2(command_buffer, &dependency);
}

bool execute_frame_graph(VkCommandBuffer command_buffer, const FramePlan& plan,
                         std::span<const GraphPass> passes, std::span<GraphImage> images,
                         VkExtent2D extent, std::string& error, const PassQueryRange* queries) {
    if (command_buffer == VK_NULL_HANDLE) {
        error = "the frame graph executor requires a command buffer";
        return false;
    }

    const bool records_time = queries != nullptr && queries->pool != VK_NULL_HANDLE;
    const auto write_timestamp = [&](std::uint32_t query) {
        if (records_time) {
            vkCmdWriteTimestamp2(command_buffer, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                                 queries->pool, query);
        }
    };

    for (std::size_t ordinal = 0; ordinal < plan.passes.size(); ++ordinal) {
        const PlannedPass& planned = plan.passes[ordinal];
        if (planned.pass_index >= passes.size()) {
            error = "the frame graph plan refers to an undeclared pass";
            return false;
        }
        for (const PlannedBarrier& barrier : planned.barriers_before) {
            if (barrier.image_index >= images.size()) {
                error = "the frame graph plan refers to an undeclared image";
                return false;
            }
        }
        const std::uint32_t first_query =
            queries != nullptr ? queries->first_query + 2U * static_cast<std::uint32_t>(ordinal)
                               : 0;
        write_timestamp(first_query);
        record_barriers(command_buffer, planned.barriers_before, images);
        for (const PlannedBarrier& barrier : planned.barriers_before) {
            images[barrier.image_index].layout = barrier.new_layout;
        }

        const GraphPass& pass = passes[planned.pass_index];
        if (pass.color.has_value() && pass.color->image_index >= images.size()) {
            error = "a frame graph pass refers to an undeclared color image";
            return false;
        }
        if (pass.depth.has_value() && pass.depth->image_index >= images.size()) {
            error = "a frame graph pass refers to an undeclared depth image";
            return false;
        }

        VkRenderingAttachmentInfo color_attachment{};
        if (pass.color.has_value()) {
            color_attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            color_attachment.imageView = images[pass.color->image_index].view;
            color_attachment.imageLayout = pass.color->layout;
            color_attachment.loadOp = pass.color->load;
            color_attachment.storeOp = pass.color->store;
            color_attachment.clearValue = pass.color->clear_value;
        }
        VkRenderingAttachmentInfo depth_attachment{};
        if (pass.depth.has_value()) {
            depth_attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            depth_attachment.imageView = images[pass.depth->image_index].view;
            depth_attachment.imageLayout = pass.depth->layout;
            depth_attachment.loadOp = pass.depth->load;
            depth_attachment.storeOp = pass.depth->store;
            depth_attachment.clearValue = pass.depth->clear_value;
        }

        const bool has_scope = pass.color.has_value() || pass.depth.has_value();
        if (has_scope) {
            VkRenderingInfo rendering{};
            rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
            rendering.renderArea = {{0, 0}, extent};
            rendering.layerCount = 1;
            rendering.colorAttachmentCount = pass.color.has_value() ? 1 : 0;
            rendering.pColorAttachments = pass.color.has_value() ? &color_attachment : nullptr;
            rendering.pDepthAttachment = pass.depth.has_value() ? &depth_attachment : nullptr;
            vkCmdBeginRendering(command_buffer, &rendering);
        }

        const bool recorded = !pass.record || pass.record(command_buffer, error);
        if (has_scope) {
            vkCmdEndRendering(command_buffer);
        }
        write_timestamp(first_query + 1);
        if (!recorded) {
            return false;
        }
    }
    return true;
}

namespace {

VkImageAspectFlags depth_aspect(VkFormat format) {
    switch (format) {
        case VK_FORMAT_D24_UNORM_S8_UINT:
        case VK_FORMAT_D32_SFLOAT_S8_UINT:
        case VK_FORMAT_D16_UNORM_S8_UINT:
            return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        default:
            return VK_IMAGE_ASPECT_DEPTH_BIT;
    }
}

VkImageLayout depth_attachment_layout(const GraphImage& image) {
    return (image.aspect & VK_IMAGE_ASPECT_STENCIL_BIT) != 0
               ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
               : VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
}

bool format_supports_samples(VkPhysicalDevice physical_device, VkFormat format,
                             VkImageUsageFlags usage, VkSampleCountFlagBits samples) {
    if (format == VK_FORMAT_UNDEFINED) {
        return false;
    }
    VkImageFormatProperties properties{};
    const VkResult result = vkGetPhysicalDeviceImageFormatProperties(
        physical_device, format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage, 0, &properties);
    return result == VK_SUCCESS && (properties.sampleCounts & samples) != 0;
}

}  // namespace

bool GraphResourcePool::create(VkPhysicalDevice physical_device, VkDevice device, VkExtent2D extent,
                               std::uint32_t requested_samples, std::string& error) {
    physical_device_ = physical_device;
    if (!choose_depth_format(error)) {
        return false;
    }
    samples_ = supported_samples(requested_samples);
    if (!create_targets(device, extent, error)) {
        return false;
    }
    return create_shadow(device, error);
}

bool GraphResourcePool::recreate_swapchain(VkDevice device, VkExtent2D extent, std::string& error) {
    return recreate_targets(device, extent, static_cast<std::uint32_t>(samples_), error);
}

bool GraphResourcePool::recreate_targets(VkDevice device, VkExtent2D extent,
                                         std::uint32_t requested_samples, std::string& error) {
    const VkSampleCountFlagBits samples = supported_samples(requested_samples);
    destroy_targets(device);
    samples_ = samples;
    return create_targets(device, extent, error);
}

void GraphResourcePool::destroy(VkDevice device) noexcept {
    destroy_targets(device);
    destroy_shadow(device);
    physical_device_ = VK_NULL_HANDLE;
    samples_ = VK_SAMPLE_COUNT_1_BIT;
    depth_format_ = VK_FORMAT_UNDEFINED;
    shadow_format_ = VK_FORMAT_UNDEFINED;
}

VkSampleCountFlagBits
GraphResourcePool::supported_samples(std::uint32_t requested_samples) const noexcept {
    if (physical_device_ == VK_NULL_HANDLE || depth_format_ == VK_FORMAT_UNDEFINED) {
        return VK_SAMPLE_COUNT_1_BIT;
    }
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physical_device_, &properties);
    const VkSampleCountFlagBits candidates[] = {VK_SAMPLE_COUNT_8_BIT, VK_SAMPLE_COUNT_4_BIT,
                                                VK_SAMPLE_COUNT_2_BIT, VK_SAMPLE_COUNT_1_BIT};
    for (const VkSampleCountFlagBits candidate : candidates) {
        if (static_cast<std::uint32_t>(candidate) > requested_samples) {
            continue;
        }
        if ((properties.limits.framebufferColorSampleCounts & candidate) == 0 ||
            (properties.limits.framebufferDepthSampleCounts & candidate) == 0) {
            continue;
        }
        if (!format_supports_samples(physical_device_, hdr_format(), scene_color_usage(candidate),
                                     candidate)) {
            continue;
        }
        if (candidate != VK_SAMPLE_COUNT_1_BIT &&
            !format_supports_samples(physical_device_, hdr_format(), hdr_usage(candidate),
                                     VK_SAMPLE_COUNT_1_BIT)) {
            continue;
        }
        if (!format_supports_samples(physical_device_, depth_format_,
                                     VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, candidate)) {
            continue;
        }
        return candidate;
    }
    return VK_SAMPLE_COUNT_1_BIT;
}

VkImageLayout GraphResourcePool::depth_layout() const noexcept {
    return depth_attachment_layout(depth_);
}

VkImageLayout GraphResourcePool::shadow_layout() const noexcept {
    return depth_attachment_layout(shadow_);
}

bool GraphResourcePool::create_targets(VkDevice device, VkExtent2D extent, std::string& error) {
    if (extent.width == 0 || extent.height == 0) {
        error = "cannot create the scene colour targets for an empty extent";
        return false;
    }
    scene_color_written_ = false;
    hdr_written_ = false;
    depth_written_ = false;

    if (multisampled()) {
        if (!create_color_target(device, extent, "multisampled scene colour target", hdr_format(),
                                 samples_, scene_color_usage(samples_), scene_color_,
                                 scene_color_memory_, error)) {
            return false;
        }
    }
    // The HDR target is required, so initialization reports a device that
    // cannot render into it instead of silently falling back to LDR.
    if (!create_color_target(device, extent, "HDR colour target", hdr_format(),
                             VK_SAMPLE_COUNT_1_BIT, hdr_usage(samples_), hdr_, hdr_memory_,
                             error)) {
        destroy_targets(device);
        return false;
    }
    if (!create_depth(device, extent, error)) {
        destroy_targets(device);
        return false;
    }
    return true;
}

void GraphResourcePool::destroy_targets(VkDevice device) noexcept {
    destroy_color_target(device, scene_color_, scene_color_memory_);
    destroy_color_target(device, hdr_, hdr_memory_);
    destroy_depth(device);
    scene_color_written_ = false;
    hdr_written_ = false;
    depth_written_ = false;
}

bool GraphResourcePool::create_color_target(VkDevice device, VkExtent2D extent,
                                            const char* description, VkFormat format,
                                            VkSampleCountFlagBits samples, VkImageUsageFlags usage,
                                            GraphImage& image, VkDeviceMemory& memory,
                                            std::string& error) {
    if (!format_supports_samples(physical_device_, format, usage, samples)) {
        error = std::string("the device cannot create the ") + description + " with " +
                std::to_string(samples) + " samples";
        return false;
    }

    VkImageCreateInfo image_info{};
    image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.format = format;
    image_info.extent = {extent.width, extent.height, 1};
    image_info.mipLevels = 1;
    image_info.arrayLayers = 1;
    image_info.samples = samples;
    image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    image_info.usage = usage;
    image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkResult result = vkCreateImage(device, &image_info, nullptr, &image.image);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateImage", result);
        return false;
    }

    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device, image.image, &requirements);
    const std::uint32_t memory_type = find_memory_type(
        physical_device_, requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (memory_type == std::numeric_limits<std::uint32_t>::max()) {
        error = std::string("no device-local memory type for the ") + description;
        destroy_color_target(device, image, memory);
        return false;
    }
    VkMemoryAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = memory_type;
    result = vkAllocateMemory(device, &allocation, nullptr, &memory);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkAllocateMemory", result);
        destroy_color_target(device, image, memory);
        return false;
    }
    result = vkBindImageMemory(device, image.image, memory, 0);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkBindImageMemory", result);
        destroy_color_target(device, image, memory);
        return false;
    }

    VkImageViewCreateInfo view_info{};
    view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view_info.image = image.image;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = format;
    view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    view_info.subresourceRange.levelCount = 1;
    view_info.subresourceRange.layerCount = 1;
    result = vkCreateImageView(device, &view_info, nullptr, &image.view);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateImageView", result);
        destroy_color_target(device, image, memory);
        return false;
    }
    image.aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    image.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    return true;
}

void GraphResourcePool::destroy_color_target(VkDevice device, GraphImage& image,
                                             VkDeviceMemory& memory) noexcept {
    if (device != VK_NULL_HANDLE) {
        if (image.view != VK_NULL_HANDLE) {
            vkDestroyImageView(device, image.view, nullptr);
        }
        if (image.image != VK_NULL_HANDLE) {
            vkDestroyImage(device, image.image, nullptr);
        }
        if (memory != VK_NULL_HANDLE) {
            vkFreeMemory(device, memory, nullptr);
        }
    }
    image = GraphImage{};
    memory = VK_NULL_HANDLE;
}

bool GraphResourcePool::choose_depth_format(std::string& error) {
    if (depth_format_ != VK_FORMAT_UNDEFINED) {
        return true;
    }
    const VkFormat candidates[] = {VK_FORMAT_D32_SFLOAT, VK_FORMAT_D24_UNORM_S8_UINT,
                                   VK_FORMAT_D16_UNORM};
    for (VkFormat candidate : candidates) {
        VkFormatProperties properties{};
        vkGetPhysicalDeviceFormatProperties(physical_device_, candidate, &properties);
        if ((properties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) !=
            0) {
            depth_format_ = candidate;
            break;
        }
    }
    if (depth_format_ == VK_FORMAT_UNDEFINED) {
        error = "no supported depth attachment format was found";
        return false;
    }
    return true;
}

bool GraphResourcePool::create_depth(VkDevice device, VkExtent2D extent, std::string& error) {
    if (extent.width == 0 || extent.height == 0) {
        error = "cannot create a depth image for an empty extent";
        return false;
    }
    if (depth_format_ == VK_FORMAT_UNDEFINED) {
        error = "the depth format must be chosen before the depth image is created";
        return false;
    }
    if (!format_supports_samples(physical_device_, depth_format_,
                                 VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, samples_)) {
        error = "the device cannot create the depth image with " + std::to_string(samples_) +
                " samples";
        return false;
    }

    VkImageCreateInfo image_info{};
    image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.format = depth_format_;
    image_info.extent = {extent.width, extent.height, 1};
    image_info.mipLevels = 1;
    image_info.arrayLayers = 1;
    image_info.samples = samples_;
    image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    image_info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkResult result = vkCreateImage(device, &image_info, nullptr, &depth_.image);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateImage", result);
        return false;
    }

    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device, depth_.image, &requirements);
    const std::uint32_t memory_type = find_memory_type(
        physical_device_, requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (memory_type == std::numeric_limits<std::uint32_t>::max()) {
        error = "no device-local memory type for the depth image";
        destroy_depth(device);
        return false;
    }
    VkMemoryAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = memory_type;
    result = vkAllocateMemory(device, &allocation, nullptr, &depth_memory_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkAllocateMemory", result);
        destroy_depth(device);
        return false;
    }
    result = vkBindImageMemory(device, depth_.image, depth_memory_, 0);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkBindImageMemory", result);
        destroy_depth(device);
        return false;
    }

    VkImageViewCreateInfo view_info{};
    view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view_info.image = depth_.image;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = depth_format_;
    view_info.subresourceRange.aspectMask = depth_aspect(depth_format_);
    view_info.subresourceRange.levelCount = 1;
    view_info.subresourceRange.layerCount = 1;
    result = vkCreateImageView(device, &view_info, nullptr, &depth_.view);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateImageView", result);
        destroy_depth(device);
        return false;
    }
    depth_.aspect = depth_aspect(depth_format_);
    depth_.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    depth_written_ = false;
    return true;
}

void GraphResourcePool::destroy_depth(VkDevice device) noexcept {
    if (device != VK_NULL_HANDLE) {
        if (depth_.view != VK_NULL_HANDLE) {
            vkDestroyImageView(device, depth_.view, nullptr);
        }
        if (depth_.image != VK_NULL_HANDLE) {
            vkDestroyImage(device, depth_.image, nullptr);
        }
        if (depth_memory_ != VK_NULL_HANDLE) {
            vkFreeMemory(device, depth_memory_, nullptr);
        }
    }
    depth_ = GraphImage{};
    depth_memory_ = VK_NULL_HANDLE;
    depth_written_ = false;
}

bool GraphResourcePool::create_shadow(VkDevice device, std::string& error) {
    if (shadow_format_ == VK_FORMAT_UNDEFINED) {
        // The shader samples through a comparison sampler, which needs the
        // depth-comparison feature as well as attachment and sampling support.
        const VkFormat candidates[] = {
            VK_FORMAT_D32_SFLOAT,        VK_FORMAT_D32_SFLOAT_S8_UINT,
            VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_X8_D24_UNORM_PACK32,
            VK_FORMAT_D16_UNORM,
        };
        const VkFormatFeatureFlags2 required =
            VK_FORMAT_FEATURE_2_DEPTH_STENCIL_ATTACHMENT_BIT |
            VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_BIT |
            VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_DEPTH_COMPARISON_BIT;
        for (VkFormat candidate : candidates) {
            VkFormatProperties3 properties3{};
            properties3.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3;
            VkFormatProperties2 properties{};
            properties.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2;
            properties.pNext = &properties3;
            vkGetPhysicalDeviceFormatProperties2(physical_device_, candidate, &properties);
            if ((properties3.optimalTilingFeatures & required) == required) {
                shadow_format_ = candidate;
                break;
            }
        }
        if (shadow_format_ == VK_FORMAT_UNDEFINED) {
            error = "no depth format supports comparison-sampled shadow maps";
            return false;
        }
    }

    VkImageCreateInfo image_info{};
    image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.format = shadow_format_;
    image_info.extent = {kShadowMapSize, kShadowMapSize, 1};
    image_info.mipLevels = 1;
    image_info.arrayLayers = kShadowLayerCount;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    image_info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkResult result = vkCreateImage(device, &image_info, nullptr, &shadow_.image);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateImage", result);
        return false;
    }

    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device, shadow_.image, &requirements);
    const std::uint32_t memory_type = find_memory_type(
        physical_device_, requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (memory_type == std::numeric_limits<std::uint32_t>::max()) {
        error = "no device-local memory type for the shadow map";
        destroy_shadow(device);
        return false;
    }
    VkMemoryAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = memory_type;
    result = vkAllocateMemory(device, &allocation, nullptr, &shadow_memory_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkAllocateMemory", result);
        destroy_shadow(device);
        return false;
    }
    result = vkBindImageMemory(device, shadow_.image, shadow_memory_, 0);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkBindImageMemory", result);
        destroy_shadow(device);
        return false;
    }

    const VkImageAspectFlags aspect = depth_aspect(shadow_format_);
    VkImageViewCreateInfo view_info{};
    view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view_info.image = shadow_.image;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    view_info.format = shadow_format_;
    view_info.subresourceRange.aspectMask = aspect;
    view_info.subresourceRange.levelCount = 1;
    view_info.subresourceRange.layerCount = kShadowLayerCount;
    result = vkCreateImageView(device, &view_info, nullptr, &shadow_.view);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateImageView", result);
        destroy_shadow(device);
        return false;
    }
    for (std::uint32_t layer = 0; layer < kShadowLayerCount; ++layer) {
        VkImageViewCreateInfo layer_info = view_info;
        layer_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        layer_info.subresourceRange.baseArrayLayer = layer;
        layer_info.subresourceRange.layerCount = 1;
        result = vkCreateImageView(device, &layer_info, nullptr, &shadow_layer_views_[layer]);
        if (result != VK_SUCCESS) {
            error = vk_failure("vkCreateImageView", result);
            destroy_shadow(device);
            return false;
        }
    }

    VkSamplerCreateInfo sampler_info{};
    sampler_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    // The fragment shader performs its own 3x3 PCF gather, so each lookup
    // must return one shadow-map texel.
    sampler_info.magFilter = VK_FILTER_NEAREST;
    sampler_info.minFilter = VK_FILTER_NEAREST;
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.compareEnable = VK_TRUE;
    sampler_info.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    sampler_info.maxLod = 0.0F;
    result = vkCreateSampler(device, &sampler_info, nullptr, &shadow_sampler_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateSampler", result);
        destroy_shadow(device);
        return false;
    }

    shadow_.aspect = aspect;
    shadow_.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    shadow_.layer_count = kShadowLayerCount;
    shadow_written_ = false;
    return true;
}

void GraphResourcePool::destroy_shadow(VkDevice device) noexcept {
    if (device != VK_NULL_HANDLE) {
        for (VkImageView& layer_view : shadow_layer_views_) {
            if (layer_view != VK_NULL_HANDLE) {
                vkDestroyImageView(device, layer_view, nullptr);
            }
        }
        if (shadow_sampler_ != VK_NULL_HANDLE) {
            vkDestroySampler(device, shadow_sampler_, nullptr);
        }
        if (shadow_.view != VK_NULL_HANDLE) {
            vkDestroyImageView(device, shadow_.view, nullptr);
        }
        if (shadow_.image != VK_NULL_HANDLE) {
            vkDestroyImage(device, shadow_.image, nullptr);
        }
        if (shadow_memory_ != VK_NULL_HANDLE) {
            vkFreeMemory(device, shadow_memory_, nullptr);
        }
    }
    shadow_ = GraphImage{};
    shadow_layer_views_ = {};
    shadow_sampler_ = VK_NULL_HANDLE;
    shadow_memory_ = VK_NULL_HANDLE;
    shadow_written_ = false;
}

}  // namespace aurora::detail
