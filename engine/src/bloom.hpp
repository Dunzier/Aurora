#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <string>
#include <vector>

namespace aurora::detail {

// Builds the Scene's bloom from the resolved HDR image: the first downsample
// applies a fixed soft-knee threshold, the chain downsamples from half
// resolution with a 13-tap filter, and a 9-tap tent filter upsamples the chain
// back with additive blending. The tone-mapping pass samples level 0 and adds
// it to the HDR image scaled by the Scene's bloom intensity.
//
// The chain is independent of the scene's sample count: it runs after the
// resolve and stays single-sample. Callers make the device idle before create,
// recreate_swapchain, and destroy.
class BloomRenderer {
public:
    BloomRenderer() = default;
    BloomRenderer(const BloomRenderer&) = delete;
    BloomRenderer& operator=(const BloomRenderer&) = delete;
    ~BloomRenderer() = default;

    // Creates the sampler, descriptors, pipelines, and half-resolution mip
    // chain for a swapchain-sized `extent`. `hdr_view` is the resolved scene
    // image the first downsample reads.
    [[nodiscard]] bool create(VkPhysicalDevice physical_device, VkDevice device, VkExtent2D extent,
                              VkImageView hdr_view, std::string& error);

    // Recreates the mip chain and its descriptors for a new extent or HDR
    // view, keeping the pipelines. The device must be idle.
    [[nodiscard]] bool recreate_swapchain(VkPhysicalDevice physical_device, VkDevice device,
                                          VkExtent2D extent, VkImageView hdr_view,
                                          std::string& error);

    // Releases everything. Safe before create and safe to call more than once.
    void destroy(VkDevice device) noexcept;

    // Level 0 of the chain: the image the tone-mapping pass samples.
    [[nodiscard]] VkImage bloom_image() const noexcept {
        return levels_.empty() ? VK_NULL_HANDLE : levels_.front().image;
    }
    [[nodiscard]] VkImageView bloom_view() const noexcept {
        return levels_.empty() ? VK_NULL_HANDLE : levels_.front().view;
    }
    [[nodiscard]] VkExtent2D bloom_extent() const noexcept {
        return levels_.empty() ? VkExtent2D{0, 0} : levels_.front().extent;
    }

    // Records the threshold, downsample, and upsample chain. The frame graph
    // must have made the HDR image readable and the bloom image writable; the
    // bloom image is left as a colour attachment.
    [[nodiscard]] bool render(VkCommandBuffer command_buffer, VkExtent2D scene_extent,
                              std::string& error) const;

private:
    struct Level {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkExtent2D extent{};
        VkDescriptorSet downsample_set = VK_NULL_HANDLE;
        VkDescriptorSet upsample_set = VK_NULL_HANDLE;
    };

    [[nodiscard]] bool create_images(VkDevice device, VkExtent2D extent, std::string& error);
    void destroy_images(VkDevice device) noexcept;
    [[nodiscard]] bool create_descriptors(VkDevice device, VkImageView hdr_view,
                                          std::string& error);
    void destroy_descriptors(VkDevice device) noexcept;
    [[nodiscard]] bool create_pipeline(std::string& error);
    void destroy_pipeline() noexcept;

    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptor_pool_ = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline downsample_pipeline_ = VK_NULL_HANDLE;
    VkPipeline upsample_pipeline_ = VK_NULL_HANDLE;
    std::vector<Level> levels_;
};

}  // namespace aurora::detail
