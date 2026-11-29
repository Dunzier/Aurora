#pragma once

#include <aurora/math.hpp>

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <string>

namespace aurora::detail {

// The camera inputs the skybox shader needs: the camera's world transform and,
// for perspective cameras, the half-field-of-view tangents. The fragment shader
// turns the fragment position into a camera-relative ray and rotates it by the
// camera's world rotation.
struct SkyboxCamera {
    Mat4 world;
    float tan_half_fov_x = 0.0F;
    float tan_half_fov_y = 0.0F;
    bool orthographic = false;
};

// The per-frame Skybox pass: a fullscreen triangle at the far plane samples a
// Scene's prepared Environment map by view ray, applies the Scene's
// Environment intensity and rotation, and writes linear radiance into the HDR
// target. Depth testing is enabled and depth writes are off; the later opaque
// pass draws geometry over the Skybox.
//
// Callers make the device idle before destroy, matching the engine's
// resource-ownership rule.
class SkyboxRenderer {
public:
    static constexpr std::uint32_t kFramesInFlight = 2;

    SkyboxRenderer() = default;
    SkyboxRenderer(const SkyboxRenderer&) = delete;
    SkyboxRenderer& operator=(const SkyboxRenderer&) = delete;
    ~SkyboxRenderer() = default;

    // Creates the sampler, descriptor sets, pipeline layout, and pipeline for
    // the HDR and depth formats the skybox renders against. `samples` is the
    // sample count of both attachments.
    [[nodiscard]] bool create(VkDevice device, VkFormat color_format, VkFormat depth_format,
                              VkSampleCountFlagBits samples, std::string& error);

    // Releases everything. The device must be idle. Safe before create and
    // safe to call more than once.
    void destroy(VkDevice device) noexcept;

    // Rebuilds the pipeline for a new attachment sample count. The device must
    // be idle.
    [[nodiscard]] bool recreate_pipeline(VkSampleCountFlagBits samples, std::string& error);

    // Records the fullscreen pass into an already-open dynamic-rendering scope
    // whose color attachment is the HDR target and depth attachment is the
    // shared depth image. `frame_index` selects the descriptor set slot, which
    // must not still be in use.
    [[nodiscard]] bool render(VkCommandBuffer command_buffer, std::uint32_t frame_index,
                              VkImageView environment_view, const SkyboxCamera& camera,
                              float intensity, float rotation, VkExtent2D extent,
                              std::string& error) const;

private:
    [[nodiscard]] bool create_pipeline(std::string& error);
    void destroy_pipeline() noexcept;

    VkDevice device_ = VK_NULL_HANDLE;
    VkFormat color_format_ = VK_FORMAT_UNDEFINED;
    VkFormat depth_format_ = VK_FORMAT_UNDEFINED;
    VkSampleCountFlagBits samples_ = VK_SAMPLE_COUNT_1_BIT;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptor_pool_ = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, kFramesInFlight> descriptor_sets_{};
    VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
};

}  // namespace aurora::detail
