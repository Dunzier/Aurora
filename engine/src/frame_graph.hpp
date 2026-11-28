#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace aurora::detail {

// An image declared to the frame graph for one frame. The plan starts from the
// initial layout and access; format, extent, and usage describe the resource
// but do not affect planning.
struct ImageDesc {
    std::string name;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{};
    VkImageUsageFlags usage = 0;
    VkImageLayout initial_layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkPipelineStageFlags2 initial_stage = 0;
    VkAccessFlags2 initial_access = 0;
};

// One pass's use of one image: the layout the image must have during the use
// and the synchronization2 stage and access that perform it.
struct ImageUse {
    std::uint32_t image = 0;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkPipelineStageFlags2 stage = 0;
    VkAccessFlags2 access = 0;
};

// A unit of work declared to the frame graph. The planner derives execution
// order from reads and writes; the name is the stable timing label.
struct PassDesc {
    std::string name;
    std::vector<ImageUse> reads;
    std::vector<ImageUse> writes;
};

// An image memory barrier to emit before a pass, in synchronization2 terms.
struct PlannedBarrier {
    std::uint32_t image = 0;
    VkImageLayout old_layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageLayout new_layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkPipelineStageFlags2 src_stage = 0;
    VkAccessFlags2 src_access = 0;
    VkPipelineStageFlags2 dst_stage = 0;
    VkAccessFlags2 dst_access = 0;
};

// A pass in execution order, with the barriers that must precede it.
struct PlannedPass {
    std::uint32_t pass_index = 0;
    std::string name;
    std::vector<PlannedBarrier> barriers_before;
};

struct FramePlan {
    std::vector<PlannedPass> passes;  // execution order
};

// Builds a plan from image and pass declarations. Every pass that writes an
// image executes before every pass that only reads it; a pass that both reads
// and writes an image counts as a writer. Writers of one image keep their
// declaration order, and independent passes keep their declaration order where
// the dependencies allow. Each pass's barrier list covers the layout transition
// and memory or execution dependency needed before the pass.
//
// Returns false and fills `error` when a declaration is invalid or the reads
// and writes form a dependency cycle. On failure `plan` is empty.
[[nodiscard]] bool build_frame_plan(std::span<const ImageDesc> images,
                                    std::span<const PassDesc> passes, FramePlan& plan,
                                    std::string& error);

}  // namespace aurora::detail
