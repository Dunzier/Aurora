#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "asset/loader.hpp"

namespace aurora::detail {

// Owns the Vulkan objects for the unlit base-colour scene path: the graphics
// pipelines, frame uniform buffers, descriptor layouts and pool, the depth
// buffer, and every scene's uploaded vertex/index buffers and sRGB textures.
//
// Callers make the device idle before destroying or recreating the swapchain
// and before releasing a scene, matching the engine's resource-ownership rule.
class SceneRenderer {
public:
    static constexpr std::uint32_t kFramesInFlight = 2;

    SceneRenderer() = default;
    SceneRenderer(const SceneRenderer&) = delete;
    SceneRenderer& operator=(const SceneRenderer&) = delete;
    ~SceneRenderer() = default;

    [[nodiscard]] bool create(VkPhysicalDevice physical_device, VkDevice device, VkQueue queue,
                              std::uint32_t queue_family, VkFormat color_format, VkExtent2D extent,
                              std::string& error);

    // Releases everything. The device must be idle. Safe before create and
    // safe to call more than once.
    void destroy(VkDevice device) noexcept;

    // Recreates the depth buffer for a new swapchain extent and, when the
    // surface format changed, the pipelines. The device must be idle.
    [[nodiscard]] bool recreate_swapchain(VkPhysicalDevice physical_device, VkDevice device,
                                          VkFormat color_format, VkExtent2D extent,
                                          std::string& error);

    // Uploads a scene's meshes and textures. Replaces any resources already
    // associated with the same scene ID.
    [[nodiscard]] bool upload_scene(const asset::LoadedScene& scene, std::uint64_t scene_id,
                                    std::string& error);

    void release_scene(std::uint64_t scene_id) noexcept;
    void release_all_scenes() noexcept;

    [[nodiscard]] VkImageView depth_view() const noexcept {
        return depth_view_;
    }

    [[nodiscard]] VkImageLayout depth_layout() const noexcept;

    // Transitions the depth image to the attachment layout used by the
    // dynamic-rendering scope. Call before vkCmdBeginRendering.
    void prepare_depth(VkCommandBuffer command_buffer) noexcept;

    // Records the scene's draws into an already-open dynamic-rendering scope.
    // A scene without a usable active camera records nothing.
    [[nodiscard]] bool render(VkCommandBuffer command_buffer, std::uint64_t scene_id,
                              const asset::LoadedScene& scene, std::uint32_t frame_index,
                              VkExtent2D extent, std::string& error);

private:
    struct Buffer {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        void* mapped = nullptr;
    };

    struct GpuPrimitive {
        Buffer vertex;
        Buffer index;
        std::uint32_t index_count = 0;
        std::size_t material = 0;
    };

    struct GpuMesh {
        std::vector<GpuPrimitive> primitives;
    };

    struct GpuTexture {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkSampler sampler = VK_NULL_HANDLE;
        VkDescriptorSet descriptor = VK_NULL_HANDLE;
    };

    struct GpuScene {
        std::vector<GpuMesh> meshes;
        std::vector<GpuTexture> textures;
    };

    [[nodiscard]] bool create_descriptor_layouts(std::string& error);
    [[nodiscard]] bool create_command_resources(std::string& error);
    [[nodiscard]] bool create_frame_uniforms(std::string& error);
    [[nodiscard]] bool create_pipelines(std::string& error);
    void destroy_pipelines() noexcept;
    [[nodiscard]] bool create_depth(VkPhysicalDevice physical_device, VkDevice device,
                                    VkExtent2D extent, std::string& error);
    void destroy_depth(VkDevice device) noexcept;
    [[nodiscard]] bool create_default_texture(std::string& error);

    [[nodiscard]] std::uint32_t find_memory_type(std::uint32_t type_bits,
                                                 VkMemoryPropertyFlags properties) const;
    [[nodiscard]] bool create_buffer(VkDeviceSize size, VkBufferUsageFlags usage,
                                     VkMemoryPropertyFlags properties, Buffer& buffer,
                                     std::string& error);
    [[nodiscard]] bool upload_buffer(const void* data, VkDeviceSize size, VkBufferUsageFlags usage,
                                     VkDeviceSize binding_offset, Buffer& buffer,
                                     std::string& error);
    [[nodiscard]] bool submit(const char* operation,
                              const std::function<void(VkCommandBuffer)>& record,
                              std::string& error);
    [[nodiscard]] bool create_texture(const asset::Image& image, const asset::SamplerState& sampler,
                                      GpuTexture& texture, std::string& error);
    void destroy_texture(GpuTexture& texture) noexcept;
    void destroy_gpu_scene(GpuScene& scene) noexcept;

    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    std::uint32_t queue_family_ = 0;

    VkDescriptorSetLayout frame_layout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout texture_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptor_pool_ = VK_NULL_HANDLE;
    VkCommandPool command_pool_ = VK_NULL_HANDLE;
    VkCommandBuffer command_buffer_ = VK_NULL_HANDLE;

    std::array<Buffer, kFramesInFlight> frame_uniforms_{};
    std::array<VkDescriptorSet, kFramesInFlight> frame_sets_{};

    VkPipeline cull_pipeline_ = VK_NULL_HANDLE;
    VkPipeline no_cull_pipeline_ = VK_NULL_HANDLE;
    VkFormat color_format_ = VK_FORMAT_UNDEFINED;
    VkFormat depth_format_ = VK_FORMAT_UNDEFINED;
    VkImage depth_image_ = VK_NULL_HANDLE;
    VkDeviceMemory depth_memory_ = VK_NULL_HANDLE;
    VkImageView depth_view_ = VK_NULL_HANDLE;
    VkExtent2D extent_{};

    GpuTexture default_texture_;
    std::unordered_map<std::uint64_t, GpuScene> scenes_;
};

}  // namespace aurora::detail
