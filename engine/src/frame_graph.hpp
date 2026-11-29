#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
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
    std::uint32_t image_index = 0;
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

// A frame graph image backed by Vulkan objects. The executor updates the
// layout to the image's last planned use; a persistent image carries that
// layout across frames, while an imported image is rebuilt each frame.
struct GraphImage {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    std::uint32_t layer_count = 1;
};

// The dynamic-rendering attachment a pass opens for an image.
struct GraphAttachment {
    std::uint32_t image_index = 0;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkAttachmentLoadOp load = VK_ATTACHMENT_LOAD_OP_LOAD;
    VkAttachmentStoreOp store = VK_ATTACHMENT_STORE_OP_STORE;
    VkClearValue clear_value{};
};

// One declared pass as the executor records it: optional color and depth
// attachments for the dynamic-rendering scope and the work inside it.
// `record` may be empty for a pass that only clears. A pass without
// attachments opens its own rendering scopes inside `record`; the shadow pass
// uses this to render each array layer separately while the graph still owns
// the image's ordering and barriers.
struct GraphPass {
    std::optional<GraphAttachment> color;
    std::optional<GraphAttachment> depth;
    std::function<bool(VkCommandBuffer, std::string&)> record;
};

// Maps one planned barrier to the synchronization2 form. The image supplies
// the handle, aspect, and layer count.
[[nodiscard]] VkImageMemoryBarrier2 to_vulkan_barrier(const PlannedBarrier& planned,
                                                      const GraphImage& image) noexcept;

// Records the barriers in one vkCmdPipelineBarrier2 call. Every barrier must
// refer to a declared image.
void record_barriers(VkCommandBuffer command_buffer, std::span<const PlannedBarrier> barriers,
                     std::span<const GraphImage> images);

// GPU timestamp query range for one execution of the frame graph. The executor
// writes one begin and end timestamp around each planned pass, in execution
// order, at `first_query + 2 * index` and `first_query + 2 * index + 1`. The
// caller owns the pool and reads the results after the frame's fence signals.
// A null pool records nothing.
struct PassQueryRange {
    VkQueryPool pool = VK_NULL_HANDLE;
    std::uint32_t first_query = 0;
};

// Executes a plan in order: each pass's barriers, then its dynamic-rendering
// scope and record callback. `passes` is indexed by declaration index. Updates
// each image's layout to its final planned layout. Records the pass timestamps
// described by `queries` when it is non-null. Returns false and fills `error`
// when the plan and the declarations disagree or a pass fails.
[[nodiscard]] bool execute_frame_graph(VkCommandBuffer command_buffer, const FramePlan& plan,
                                       std::span<const GraphPass> passes,
                                       std::span<GraphImage> images, VkExtent2D extent,
                                       std::string& error, const PassQueryRange* queries = nullptr);

// Owns the frame graph's persistent images: the swapchain-sized HDR colour
// target and depth image, recreated on resize, and the fixed-size four-layer
// shadow map. All keep their layouts across frames. The device must be idle
// before destroy or recreate.
class GraphResourcePool {
public:
    GraphResourcePool() = default;
    GraphResourcePool(const GraphResourcePool&) = delete;
    GraphResourcePool& operator=(const GraphResourcePool&) = delete;
    ~GraphResourcePool() = default;

    [[nodiscard]] bool create(VkPhysicalDevice physical_device, VkDevice device, VkExtent2D extent,
                              std::string& error);
    [[nodiscard]] bool recreate_swapchain(VkDevice device, VkExtent2D extent, std::string& error);
    void destroy(VkDevice device) noexcept;

    // The scene pass renders linear radiance into the 16-bit float target and
    // the tone-mapping pass samples it.
    [[nodiscard]] static constexpr VkFormat hdr_format() noexcept {
        return VK_FORMAT_R16G16B16A16_SFLOAT;
    }
    [[nodiscard]] const GraphImage& hdr() const noexcept {
        return hdr_;
    }
    [[nodiscard]] bool hdr_written() const noexcept {
        return hdr_written_;
    }

    // Records that a frame used the HDR target and left it in `layout`.
    void record_hdr_use(VkImageLayout layout) noexcept {
        hdr_.layout = layout;
        hdr_written_ = true;
    }

    [[nodiscard]] VkFormat depth_format() const noexcept {
        return depth_format_;
    }
    [[nodiscard]] VkImageLayout depth_layout() const noexcept;
    [[nodiscard]] const GraphImage& depth() const noexcept {
        return depth_;
    }
    [[nodiscard]] bool depth_written() const noexcept {
        return depth_written_;
    }

    // Records that a frame used the depth image and left it in `layout`.
    void record_depth_use(VkImageLayout layout) noexcept {
        depth_.layout = layout;
        depth_written_ = true;
    }

    static constexpr std::uint32_t kShadowMapSize = 2048;
    static constexpr std::uint32_t kShadowLayerCount = 4;

    [[nodiscard]] VkFormat shadow_format() const noexcept {
        return shadow_format_;
    }
    [[nodiscard]] VkImageLayout shadow_layout() const noexcept;
    [[nodiscard]] const GraphImage& shadow() const noexcept {
        return shadow_;
    }
    [[nodiscard]] VkImageView shadow_view() const noexcept {
        return shadow_.view;
    }
    [[nodiscard]] VkImageView shadow_layer_view(std::uint32_t layer) const noexcept {
        return layer < shadow_layer_views_.size() ? shadow_layer_views_[layer] : VK_NULL_HANDLE;
    }
    [[nodiscard]] VkSampler shadow_sampler() const noexcept {
        return shadow_sampler_;
    }
    [[nodiscard]] bool shadow_written() const noexcept {
        return shadow_written_;
    }

    // Records that a frame used the shadow map and left it in `layout`.
    void record_shadow_use(VkImageLayout layout) noexcept {
        shadow_.layout = layout;
        shadow_written_ = true;
    }

private:
    [[nodiscard]] bool create_hdr(VkDevice device, VkExtent2D extent, std::string& error);
    void destroy_hdr(VkDevice device) noexcept;
    [[nodiscard]] bool create_depth(VkDevice device, VkExtent2D extent, std::string& error);
    void destroy_depth(VkDevice device) noexcept;
    [[nodiscard]] bool create_shadow(VkDevice device, std::string& error);
    void destroy_shadow(VkDevice device) noexcept;

    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    GraphImage hdr_{};
    VkDeviceMemory hdr_memory_ = VK_NULL_HANDLE;
    bool hdr_written_ = false;

    VkFormat depth_format_ = VK_FORMAT_UNDEFINED;
    GraphImage depth_{};
    VkDeviceMemory depth_memory_ = VK_NULL_HANDLE;
    bool depth_written_ = false;

    VkFormat shadow_format_ = VK_FORMAT_UNDEFINED;
    GraphImage shadow_{};
    VkDeviceMemory shadow_memory_ = VK_NULL_HANDLE;
    std::array<VkImageView, kShadowLayerCount> shadow_layer_views_{};
    VkSampler shadow_sampler_ = VK_NULL_HANDLE;
    bool shadow_written_ = false;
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
