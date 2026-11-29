#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "asset/image.hpp"

namespace aurora::detail {

// The prepared Environment maps and samplers a Scene's Skybox and image-based
// lighting sample. A Scene without an Environment reports every handle as
// null, so `valid` is false.
struct EnvironmentMaps {
    VkImageView skybox = VK_NULL_HANDLE;
    VkImageView irradiance = VK_NULL_HANDLE;
    VkImageView prefiltered = VK_NULL_HANDLE;
    VkImageView brdf_lut = VK_NULL_HANDLE;
    VkSampler cube_sampler = VK_NULL_HANDLE;
    VkSampler lut_sampler = VK_NULL_HANDLE;

    [[nodiscard]] bool valid() const noexcept {
        return skybox != VK_NULL_HANDLE && irradiance != VK_NULL_HANDLE &&
               prefiltered != VK_NULL_HANDLE && brdf_lut != VK_NULL_HANDLE &&
               cube_sampler != VK_NULL_HANDLE && lut_sampler != VK_NULL_HANDLE;
    }
};

// One frame's image-based lighting inputs: the prepared maps and the Scene's
// Environment intensity and rotation settings.
struct IblLighting {
    EnvironmentMaps maps;
    float intensity = 1.0F;
    float rotation = 0.0F;
};

// Prepares the GPU maps the image-based-lighting path samples: a 512x512
// Environment map with mips, a 32x32 Irradiance map, a 128x128 GGX Prefiltered
// environment map across roughness mips, and one engine-wide 128x128 RG16F
// BRDF LUT.
//
// The precompute runs as one-off command submissions outside the frame graph
// and blocks until its fence signals. The BRDF LUT is built on the first load
// and kept until shutdown; every Environment's other maps are cached until it
// is replaced, cleared, its Scene is destroyed, or the engine shuts down.
//
// Callers make the device idle before bake, release, and destroy, matching the
// engine's resource-ownership rule.
class EnvironmentBaker {
public:
    static constexpr std::uint32_t kEnvironmentSize = 512;
    static constexpr std::uint32_t kEnvironmentMipCount = 10;
    static constexpr std::uint32_t kIrradianceSize = 32;
    static constexpr std::uint32_t kPrefilteredSize = 128;
    static constexpr std::uint32_t kPrefilteredMipCount = 5;
    static constexpr std::uint32_t kBrdfLutSize = 128;

    EnvironmentBaker() = default;
    EnvironmentBaker(const EnvironmentBaker&) = delete;
    EnvironmentBaker& operator=(const EnvironmentBaker&) = delete;
    ~EnvironmentBaker() = default;

    // Creates the samplers, descriptor sets, pipeline layouts, pipelines, and
    // command resources. Returns false and fills `error` when a Vulkan object
    // cannot be created.
    [[nodiscard]] bool create(VkPhysicalDevice physical_device, VkDevice device, VkQueue queue,
                              std::uint32_t queue_family, std::string& error);

    // Bakes the maps for `scene_id`, replacing any Environment already cached
    // for the Scene. The previous maps stay intact when preparation fails.
    // Logs the precompute duration on success.
    [[nodiscard]] bool bake(std::uint64_t scene_id, const asset::FloatImage& image,
                            std::string& error);

    // The prepared Environment maps and samplers for a Scene, or an empty set
    // when the Scene has no Environment.
    [[nodiscard]] EnvironmentMaps maps(std::uint64_t scene_id) const noexcept;

    // Releases one Scene's prepared maps.
    void release(std::uint64_t scene_id) noexcept;

    // Releases every Scene's prepared maps and the engine-wide BRDF LUT.
    // Safe before create and safe to call more than once.
    void destroy(VkDevice device) noexcept;

private:
    struct GpuImage {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t mips = 1;
    };

    struct Buffer {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
    };

    struct Prepared {
        GpuImage environment;
        GpuImage irradiance;
        GpuImage prefiltered;
    };

    [[nodiscard]] bool create_samplers(std::string& error);
    [[nodiscard]] bool create_descriptors(std::string& error);
    [[nodiscard]] bool create_pipelines(std::string& error);
    [[nodiscard]] bool create_command_resources(std::string& error);

    [[nodiscard]] bool check_formats(bool& blittable, std::string& error) const;
    [[nodiscard]] bool ensure_brdf_lut(bool& created, std::string& error);
    [[nodiscard]] bool create_source(const asset::FloatImage& pixels, bool blittable,
                                     GpuImage& source, Buffer& staging, std::string& error);
    [[nodiscard]] bool create_image(VkFormat format, VkImageType type, std::uint32_t width,
                                    std::uint32_t height, std::uint32_t layers, std::uint32_t mips,
                                    VkImageUsageFlags usage, GpuImage& image, std::string& error);
    [[nodiscard]] bool create_face_views(const GpuImage& image, std::vector<VkImageView>& views,
                                         std::string& error);
    [[nodiscard]] bool create_buffer(VkDeviceSize size, VkBufferUsageFlags usage,
                                     VkMemoryPropertyFlags properties, Buffer& buffer,
                                     std::string& error);
    [[nodiscard]] bool submit(const char* operation,
                              const std::function<void(VkCommandBuffer)>& record,
                              std::string& error);

    void record_brdf_lut(VkCommandBuffer command_buffer);
    void record_source_upload(VkCommandBuffer command_buffer, const GpuImage& source,
                              VkBuffer staging, const asset::FloatImage& pixels, bool blittable);
    void record_environment(VkCommandBuffer command_buffer, const GpuImage& environment,
                            const std::vector<VkImageView>& views, const GpuImage& source);
    void record_irradiance(VkCommandBuffer command_buffer, const GpuImage& irradiance,
                           const std::vector<VkImageView>& views);
    void record_prefiltered(VkCommandBuffer command_buffer, const GpuImage& prefiltered,
                            const std::vector<VkImageView>& views);
    void update_descriptors(const GpuImage& source, const GpuImage& environment);

    void destroy_image(GpuImage& image) noexcept;
    void destroy_buffer(Buffer& buffer) noexcept;
    void destroy_prepared(Prepared& prepared) noexcept;
    void destroy_face_views(std::vector<VkImageView>& views) noexcept;
    void destroy_pipelines() noexcept;
    void release_all() noexcept;

    VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    std::uint32_t queue_family_ = 0;
    std::uint32_t max_image_dimension_ = 0;

    VkSampler source_sampler_ = VK_NULL_HANDLE;
    VkSampler cube_sampler_ = VK_NULL_HANDLE;
    VkSampler lut_sampler_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptor_pool_ = VK_NULL_HANDLE;
    VkDescriptorSet equirect_set_ = VK_NULL_HANDLE;
    VkDescriptorSet cube_set_ = VK_NULL_HANDLE;

    VkPipelineLayout textured_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout lut_layout_ = VK_NULL_HANDLE;
    VkPipeline equirect_pipeline_ = VK_NULL_HANDLE;
    VkPipeline irradiance_pipeline_ = VK_NULL_HANDLE;
    VkPipeline prefilter_pipeline_ = VK_NULL_HANDLE;
    VkPipeline brdf_pipeline_ = VK_NULL_HANDLE;

    VkCommandPool command_pool_ = VK_NULL_HANDLE;
    VkCommandBuffer command_buffer_ = VK_NULL_HANDLE;

    GpuImage brdf_lut_;
    std::unordered_map<std::uint64_t, Prepared> prepared_;
};

}  // namespace aurora::detail
