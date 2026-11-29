#pragma once

#include <vulkan/vulkan.h>

#include <string>

namespace aurora::detail {

// The tone-mapping pass: a fullscreen triangle adds the Scene's bloom to the
// HDR colour target, applies the Scene's exposure and the ACES fitted curve,
// and writes the swapchain image. An sRGB swapchain format encodes the result
// in the attachment; any other format gets the sRGB transfer applied in the
// shader.
//
// Callers make the device idle before create, recreate_swapchain, destroy, and
// before releasing either sampled view.
class ToneMapper {
public:
    ToneMapper() = default;
    ToneMapper(const ToneMapper&) = delete;
    ToneMapper& operator=(const ToneMapper&) = delete;
    ~ToneMapper() = default;

    // Creates the sampler, descriptors, pipeline layout, and pipeline. Returns
    // false and fills `error` when the color format or either sampled view is
    // missing or a Vulkan object cannot be created.
    [[nodiscard]] bool create(VkDevice device, VkFormat color_format, VkImageView hdr_view,
                              VkImageView bloom_view, std::string& error);

    // Rebinds the sampled views after the frame graph or bloom chain recreates
    // them and rebuilds the pipeline when the swapchain format changed. Safe
    // before create only when `error` reports it; the device must be idle.
    [[nodiscard]] bool recreate_swapchain(VkFormat color_format, VkImageView hdr_view,
                                          VkImageView bloom_view, std::string& error);

    // Records the fullscreen pass into an already-open dynamic-rendering scope
    // whose color attachment is the swapchain image. The bloom is added before
    // exposure and the ACES curve.
    [[nodiscard]] bool render(VkCommandBuffer command_buffer, float exposure, float bloom_intensity,
                              VkExtent2D extent, std::string& error) const;

    // Releases everything. Safe before create and safe to call more than once.
    void destroy(VkDevice device) noexcept;

private:
    [[nodiscard]] bool create_pipeline(std::string& error);
    void destroy_pipeline() noexcept;
    [[nodiscard]] bool write_descriptor(VkImageView hdr_view, VkImageView bloom_view,
                                        std::string& error);

    VkDevice device_ = VK_NULL_HANDLE;
    VkFormat color_format_ = VK_FORMAT_UNDEFINED;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptor_pool_ = VK_NULL_HANDLE;
    VkDescriptorSet descriptor_set_ = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
};

}  // namespace aurora::detail
