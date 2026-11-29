#include "ibl.hpp"

#include "ibl_brdf_frag_spirv.hpp"
#include "ibl_equirect_frag_spirv.hpp"
#include "ibl_irradiance_frag_spirv.hpp"
#include "ibl_prefilter_frag_spirv.hpp"
#include "ibl_vert_spirv.hpp"

#include <aurora/log.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <functional>
#include <iomanip>
#include <limits>
#include <sstream>
#include <utility>

#include "vulkan_common.hpp"

namespace aurora::detail {
namespace {

struct IblPushConstants {
    std::int32_t face = 0;
    std::int32_t output_size = 0;
    std::int32_t source_size = 0;
    std::int32_t source_height = 0;
    float roughness = 0.0F;
};

static_assert(sizeof(IblPushConstants) == 20, "the IBL push constants must match the shader block");

void transition_image(VkCommandBuffer command_buffer, VkImage image, VkImageLayout old_layout,
                      VkImageLayout new_layout, VkImageAspectFlags aspect, std::uint32_t base_level,
                      std::uint32_t level_count, std::uint32_t base_layer,
                      std::uint32_t layer_count, VkAccessFlags source_access,
                      VkAccessFlags destination_access, VkPipelineStageFlags source_stage,
                      VkPipelineStageFlags destination_stage) {
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = old_layout;
    barrier.newLayout = new_layout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = aspect;
    barrier.subresourceRange.baseMipLevel = base_level;
    barrier.subresourceRange.levelCount = level_count;
    barrier.subresourceRange.baseArrayLayer = base_layer;
    barrier.subresourceRange.layerCount = layer_count;
    barrier.srcAccessMask = source_access;
    barrier.dstAccessMask = destination_access;
    vkCmdPipelineBarrier(command_buffer, source_stage, destination_stage, 0, 0, nullptr, 0, nullptr,
                         1, &barrier);
}

std::uint32_t mip_count(std::uint32_t width, std::uint32_t height) noexcept {
    std::uint32_t levels = 1;
    std::uint32_t largest = std::max(width, height);
    while (largest > 1) {
        largest /= 2;
        ++levels;
    }
    return levels;
}

// IEEE binary32 to binary16 with round-to-nearest-even. Environment radiance
// beyond the half-float range saturates, matching the 16-bit float maps it is
// rendered into.
std::uint16_t float_to_half(float value) noexcept {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const std::uint32_t sign = (bits >> 16U) & 0x8000U;
    const std::uint32_t exponent = (bits >> 23U) & 0xFFU;
    const std::uint32_t mantissa = bits & 0x7FFFFFU;
    if (exponent == 0xFFU) {
        const std::uint16_t payload = mantissa != 0 ? 0x200U : 0U;
        return static_cast<std::uint16_t>(sign | 0x7C00U | payload);
    }
    const int half_exponent = static_cast<int>(exponent) - 127 + 15;
    if (half_exponent >= 0x1F) {
        return static_cast<std::uint16_t>(sign | 0x7C00U);
    }
    if (half_exponent <= 0) {
        if (half_exponent < -10) {
            return static_cast<std::uint16_t>(sign);
        }
        const std::uint32_t normalized = mantissa | 0x800000U;
        const int shift = 14 - half_exponent;
        std::uint32_t rounded = normalized >> shift;
        const std::uint32_t remainder = normalized & ((1U << shift) - 1U);
        const std::uint32_t halfway = 1U << (shift - 1);
        if (remainder > halfway || (remainder == halfway && (rounded & 1U) != 0)) {
            ++rounded;
        }
        return static_cast<std::uint16_t>(sign | rounded);
    }
    std::uint32_t result =
        sign | (static_cast<std::uint32_t>(half_exponent) << 10U) | (mantissa >> 13U);
    const std::uint32_t remainder = mantissa & 0x1FFFU;
    if (remainder > 0x1000U || (remainder == 0x1000U && (result & 1U) != 0)) {
        ++result;
    }
    return static_cast<std::uint16_t>(result);
}

VkShaderModule create_shader_module(VkDevice device, const std::uint8_t* code, std::size_t size,
                                    std::string& error) {
    VkShaderModuleCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = size;
    info.pCode = reinterpret_cast<const std::uint32_t*>(code);
    VkShaderModule module = VK_NULL_HANDLE;
    const VkResult result = vkCreateShaderModule(device, &info, nullptr, &module);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateShaderModule", result);
        return VK_NULL_HANDLE;
    }
    return module;
}

bool format_supports(VkPhysicalDevice physical_device, VkFormat format,
                     VkFormatFeatureFlags required) {
    VkFormatProperties properties{};
    vkGetPhysicalDeviceFormatProperties(physical_device, format, &properties);
    return (properties.optimalTilingFeatures & required) == required;
}

}  // namespace

bool EnvironmentBaker::create(VkPhysicalDevice physical_device, VkDevice device, VkQueue queue,
                              std::uint32_t queue_family, std::string& error) {
    destroy(device);
    if (device == VK_NULL_HANDLE || queue == VK_NULL_HANDLE) {
        error = "the environment baker requires a device and queue";
        return false;
    }
    physical_device_ = physical_device;
    device_ = device;
    queue_ = queue;
    queue_family_ = queue_family;
    VkPhysicalDeviceProperties device_properties{};
    vkGetPhysicalDeviceProperties(physical_device_, &device_properties);
    max_image_dimension_ = device_properties.limits.maxImageDimension2D;

    if (!create_samplers(error) || !create_descriptors(error) || !create_pipelines(error) ||
        !create_command_resources(error)) {
        destroy(device);
        return false;
    }
    return true;
}

bool EnvironmentBaker::create_samplers(std::string& error) {
    VkSamplerCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    info.magFilter = VK_FILTER_LINEAR;
    info.minFilter = VK_FILTER_LINEAR;
    info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    info.maxLod = VK_LOD_CLAMP_NONE;

    info.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkResult result = vkCreateSampler(device_, &info, nullptr, &source_sampler_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateSampler", result);
        return false;
    }

    info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    result = vkCreateSampler(device_, &info, nullptr, &cube_sampler_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateSampler", result);
        return false;
    }

    info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    info.maxLod = 0.0F;
    result = vkCreateSampler(device_, &info, nullptr, &lut_sampler_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateSampler", result);
        return false;
    }
    return true;
}

bool EnvironmentBaker::create_descriptors(std::string& error) {
    VkDescriptorSetLayoutBinding binding{};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout_info.bindingCount = 1;
    layout_info.pBindings = &binding;
    VkResult result = vkCreateDescriptorSetLayout(device_, &layout_info, nullptr, &set_layout_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateDescriptorSetLayout", result);
        return false;
    }

    VkDescriptorPoolSize size{};
    size.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    size.descriptorCount = 2;
    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = 2;
    pool_info.poolSizeCount = 1;
    pool_info.pPoolSizes = &size;
    result = vkCreateDescriptorPool(device_, &pool_info, nullptr, &descriptor_pool_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateDescriptorPool", result);
        return false;
    }

    const VkDescriptorSetLayout layouts[2] = {set_layout_, set_layout_};
    VkDescriptorSet sets[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkDescriptorSetAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocation.descriptorPool = descriptor_pool_;
    allocation.descriptorSetCount = 2;
    allocation.pSetLayouts = layouts;
    result = vkAllocateDescriptorSets(device_, &allocation, sets);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkAllocateDescriptorSets", result);
        return false;
    }
    equirect_set_ = sets[0];
    cube_set_ = sets[1];
    return true;
}

bool EnvironmentBaker::create_pipelines(std::string& error) {
    if (device_ == VK_NULL_HANDLE || set_layout_ == VK_NULL_HANDLE) {
        error = "cannot create the IBL pipelines without a device and descriptor layout";
        return false;
    }
    if (kIblVertexShaderSize % 4 != 0 || kIblEquirectFragmentShaderSize % 4 != 0 ||
        kIblIrradianceFragmentShaderSize % 4 != 0 || kIblPrefilterFragmentShaderSize % 4 != 0 ||
        kIblBrdfFragmentShaderSize % 4 != 0) {
        error = "embedded IBL SPIR-V modules are not 4-byte aligned in size";
        return false;
    }

    VkPushConstantRange push_range{};
    push_range.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    push_range.offset = 0;
    push_range.size = sizeof(IblPushConstants);

    VkPipelineLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout_info.setLayoutCount = 1;
    layout_info.pSetLayouts = &set_layout_;
    layout_info.pushConstantRangeCount = 1;
    layout_info.pPushConstantRanges = &push_range;
    VkResult result = vkCreatePipelineLayout(device_, &layout_info, nullptr, &textured_layout_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreatePipelineLayout", result);
        return false;
    }

    layout_info.setLayoutCount = 0;
    layout_info.pSetLayouts = nullptr;
    result = vkCreatePipelineLayout(device_, &layout_info, nullptr, &lut_layout_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreatePipelineLayout", result);
        return false;
    }

    VkShaderModule vertex_module =
        create_shader_module(device_, kIblVertexShader, kIblVertexShaderSize, error);
    if (vertex_module == VK_NULL_HANDLE) {
        return false;
    }

    VkPipelineVertexInputStateCreateInfo vertex_input{};
    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

    VkPipelineInputAssemblyStateCreateInfo assembly{};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo viewport_state{};
    viewport_state.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport_state.viewportCount = 1;
    viewport_state.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterisation{};
    rasterisation.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterisation.polygonMode = VK_POLYGON_MODE_FILL;
    rasterisation.cullMode = VK_CULL_MODE_NONE;
    rasterisation.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterisation.lineWidth = 1.0F;

    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo depth_stencil{};
    depth_stencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;

    VkPipelineColorBlendAttachmentState blend_attachment{};
    blend_attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                      VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    blend_attachment.blendEnable = VK_FALSE;
    VkPipelineColorBlendStateCreateInfo color_blend{};
    color_blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    color_blend.attachmentCount = 1;
    color_blend.pAttachments = &blend_attachment;

    const VkDynamicState dynamic_states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamic_states;

    const auto build_pipeline = [&](const std::uint8_t* fragment_code, std::size_t fragment_size,
                                    VkPipelineLayout layout, VkFormat color_format,
                                    VkPipeline& pipeline) -> bool {
        VkShaderModule fragment_module =
            create_shader_module(device_, fragment_code, fragment_size, error);
        if (fragment_module == VK_NULL_HANDLE) {
            return false;
        }
        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vertex_module;
        stages[0].pName = "main";
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = fragment_module;
        stages[1].pName = "main";

        VkPipelineRenderingCreateInfo rendering{};
        rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachmentFormats = &color_format;

        VkGraphicsPipelineCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        info.pNext = &rendering;
        info.stageCount = 2;
        info.pStages = stages;
        info.pVertexInputState = &vertex_input;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport_state;
        info.pRasterizationState = &rasterisation;
        info.pMultisampleState = &multisampling;
        info.pDepthStencilState = &depth_stencil;
        info.pColorBlendState = &color_blend;
        info.pDynamicState = &dynamic;
        info.layout = layout;
        const VkResult create_result =
            vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
        vkDestroyShaderModule(device_, fragment_module, nullptr);
        if (create_result != VK_SUCCESS) {
            error = vk_failure("vkCreateGraphicsPipelines", create_result);
            return false;
        }
        return true;
    };

    const bool built =
        build_pipeline(kIblEquirectFragmentShader, kIblEquirectFragmentShaderSize, textured_layout_,
                       VK_FORMAT_R16G16B16A16_SFLOAT, equirect_pipeline_) &&
        build_pipeline(kIblIrradianceFragmentShader, kIblIrradianceFragmentShaderSize,
                       textured_layout_, VK_FORMAT_R16G16B16A16_SFLOAT, irradiance_pipeline_) &&
        build_pipeline(kIblPrefilterFragmentShader, kIblPrefilterFragmentShaderSize,
                       textured_layout_, VK_FORMAT_R16G16B16A16_SFLOAT, prefilter_pipeline_) &&
        build_pipeline(kIblBrdfFragmentShader, kIblBrdfFragmentShaderSize, lut_layout_,
                       VK_FORMAT_R16G16_SFLOAT, brdf_pipeline_);
    vkDestroyShaderModule(device_, vertex_module, nullptr);
    if (!built) {
        destroy_pipelines();
        return false;
    }
    return true;
}

bool EnvironmentBaker::create_command_resources(std::string& error) {
    VkCommandPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool_info.queueFamilyIndex = queue_family_;
    VkResult result = vkCreateCommandPool(device_, &pool_info, nullptr, &command_pool_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateCommandPool", result);
        return false;
    }

    VkCommandBufferAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocation.commandPool = command_pool_;
    allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocation.commandBufferCount = 1;
    result = vkAllocateCommandBuffers(device_, &allocation, &command_buffer_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkAllocateCommandBuffers", result);
        return false;
    }
    return true;
}

bool EnvironmentBaker::check_formats(bool& blittable, std::string& error) const {
    constexpr VkFormatFeatureFlags kRenderAndSample =
        VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    if (!format_supports(physical_device_, VK_FORMAT_R16G16B16A16_SFLOAT, kRenderAndSample)) {
        error = "the device cannot render and sample 16-bit float cubemaps";
        return false;
    }
    if (!format_supports(physical_device_, VK_FORMAT_R16G16_SFLOAT, kRenderAndSample)) {
        error = "the device cannot build the RG16F BRDF LUT";
        return false;
    }

    constexpr VkFormatFeatureFlags kSourceRequired =
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT |
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    if (!format_supports(physical_device_, VK_FORMAT_R16G16B16A16_SFLOAT, kSourceRequired)) {
        error = "the device cannot sample 16-bit float environment images";
        return false;
    }
    VkFormatProperties source_properties{};
    vkGetPhysicalDeviceFormatProperties(physical_device_, VK_FORMAT_R16G16B16A16_SFLOAT,
                                        &source_properties);
    constexpr VkFormatFeatureFlags kBlit =
        VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT;
    blittable = (source_properties.optimalTilingFeatures & kBlit) == kBlit;
    return true;
}

bool EnvironmentBaker::create_image(VkFormat format, VkImageType type, std::uint32_t width,
                                    std::uint32_t height, std::uint32_t layers, std::uint32_t mips,
                                    VkImageUsageFlags usage, GpuImage& image, std::string& error) {
    const bool cube = layers == 6;
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.flags = cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
    info.imageType = type;
    info.format = format;
    info.extent = {width, height, 1};
    info.mipLevels = mips;
    info.arrayLayers = layers;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkResult result = vkCreateImage(device_, &info, nullptr, &image.image);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateImage", result);
        return false;
    }

    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device_, image.image, &requirements);
    const std::uint32_t memory_type = find_memory_type(
        physical_device_, requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (memory_type == std::numeric_limits<std::uint32_t>::max()) {
        error = "no device-local memory type for an environment image";
        destroy_image(image);
        return false;
    }
    VkMemoryAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = memory_type;
    result = vkAllocateMemory(device_, &allocation, nullptr, &image.memory);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkAllocateMemory", result);
        destroy_image(image);
        return false;
    }
    result = vkBindImageMemory(device_, image.image, image.memory, 0);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkBindImageMemory", result);
        destroy_image(image);
        return false;
    }
    image.width = width;
    image.height = height;
    image.mips = mips;

    VkImageViewCreateInfo view_info{};
    view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view_info.image = image.image;
    view_info.viewType = cube ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = format;
    view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    view_info.subresourceRange.levelCount = mips;
    view_info.subresourceRange.layerCount = layers;
    result = vkCreateImageView(device_, &view_info, nullptr, &image.view);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateImageView", result);
        destroy_image(image);
        return false;
    }
    return true;
}

bool EnvironmentBaker::create_face_views(const GpuImage& image, std::vector<VkImageView>& views,
                                         std::string& error) {
    views.assign(static_cast<std::size_t>(image.mips) * 6U, VK_NULL_HANDLE);
    for (std::uint32_t level = 0; level < image.mips; ++level) {
        for (std::uint32_t face = 0; face < 6; ++face) {
            VkImageViewCreateInfo info{};
            info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            info.image = image.image;
            info.viewType = VK_IMAGE_VIEW_TYPE_2D;
            info.format = VK_FORMAT_R16G16B16A16_SFLOAT;
            info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            info.subresourceRange.baseMipLevel = level;
            info.subresourceRange.levelCount = 1;
            info.subresourceRange.baseArrayLayer = face;
            info.subresourceRange.layerCount = 1;
            const VkResult result =
                vkCreateImageView(device_, &info, nullptr, &views[level * 6U + face]);
            if (result != VK_SUCCESS) {
                error = vk_failure("vkCreateImageView", result);
                return false;
            }
        }
    }
    return true;
}

bool EnvironmentBaker::create_buffer(VkDeviceSize size, VkBufferUsageFlags usage,
                                     VkMemoryPropertyFlags properties, Buffer& buffer,
                                     std::string& error) {
    VkBufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = size;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkResult result = vkCreateBuffer(device_, &info, nullptr, &buffer.buffer);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateBuffer", result);
        return false;
    }
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(device_, buffer.buffer, &requirements);
    const std::uint32_t memory_type =
        find_memory_type(physical_device_, requirements.memoryTypeBits, properties);
    if (memory_type == std::numeric_limits<std::uint32_t>::max()) {
        error = "no suitable memory type for the environment staging buffer";
        destroy_buffer(buffer);
        return false;
    }
    VkMemoryAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = memory_type;
    result = vkAllocateMemory(device_, &allocation, nullptr, &buffer.memory);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkAllocateMemory", result);
        destroy_buffer(buffer);
        return false;
    }
    result = vkBindBufferMemory(device_, buffer.buffer, buffer.memory, 0);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkBindBufferMemory", result);
        destroy_buffer(buffer);
        return false;
    }
    return true;
}

bool EnvironmentBaker::create_source(const asset::FloatImage& pixels, bool blittable,
                                     GpuImage& source, Buffer& staging, std::string& error) {
    const std::uint32_t levels = blittable ? mip_count(pixels.width, pixels.height) : 1;
    VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (blittable) {
        usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }
    if (!create_image(VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_TYPE_2D, pixels.width, pixels.height,
                      1, levels, usage, source, error)) {
        return false;
    }
    const VkDeviceSize bytes =
        static_cast<VkDeviceSize>(pixels.width) * pixels.height * 4U * sizeof(std::uint16_t);
    if (!create_buffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       staging, error)) {
        destroy_image(source);
        return false;
    }
    void* mapped = nullptr;
    VkResult result = vkMapMemory(device_, staging.memory, 0, bytes, 0, &mapped);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkMapMemory", result);
        destroy_buffer(staging);
        destroy_image(source);
        return false;
    }
    auto* output = static_cast<std::uint16_t*>(mapped);
    const std::size_t pixel_count =
        static_cast<std::size_t>(pixels.width) * static_cast<std::size_t>(pixels.height);
    for (std::size_t index = 0; index < pixel_count; ++index) {
        output[index * 4 + 0] = float_to_half(pixels.pixels[index * 3 + 0]);
        output[index * 4 + 1] = float_to_half(pixels.pixels[index * 3 + 1]);
        output[index * 4 + 2] = float_to_half(pixels.pixels[index * 3 + 2]);
        output[index * 4 + 3] = 0x3C00U;
    }
    vkUnmapMemory(device_, staging.memory);
    return true;
}

bool EnvironmentBaker::ensure_brdf_lut(bool& created, std::string& error) {
    created = false;
    if (brdf_lut_.image != VK_NULL_HANDLE) {
        return true;
    }
    if (!create_image(VK_FORMAT_R16G16_SFLOAT, VK_IMAGE_TYPE_2D, kBrdfLutSize, kBrdfLutSize, 1, 1,
                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, brdf_lut_,
                      error)) {
        return false;
    }
    created = true;
    return true;
}

bool EnvironmentBaker::bake(std::uint64_t scene_id, const asset::FloatImage& image,
                            std::string& error) {
    if (device_ == VK_NULL_HANDLE || command_buffer_ == VK_NULL_HANDLE) {
        error = "the environment baker is not initialized";
        return false;
    }
    if (image.width == 0 || image.height == 0 ||
        image.pixels.size() !=
            static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height) * 3U) {
        error = "cannot prepare an empty or malformed environment image";
        return false;
    }
    if (image.width > max_image_dimension_ || image.height > max_image_dimension_) {
        error = "the environment image exceeds the device's maximum 2D image dimension";
        return false;
    }
    bool blittable = false;
    if (!check_formats(blittable, error)) {
        return false;
    }

    Prepared prepared;
    GpuImage source;
    Buffer staging;
    std::vector<VkImageView> environment_views;
    std::vector<VkImageView> irradiance_views;
    std::vector<VkImageView> prefiltered_views;
    bool lut_created = false;

    const auto fail = [&] {
        destroy_face_views(environment_views);
        destroy_face_views(irradiance_views);
        destroy_face_views(prefiltered_views);
        destroy_prepared(prepared);
        destroy_image(source);
        destroy_buffer(staging);
        if (lut_created) {
            destroy_image(brdf_lut_);
        }
    };

    const auto start = std::chrono::steady_clock::now();
    if (!ensure_brdf_lut(lut_created, error) ||
        !create_source(image, blittable, source, staging, error) ||
        !create_image(VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_TYPE_2D, kEnvironmentSize,
                      kEnvironmentSize, 6, kEnvironmentMipCount,
                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                      prepared.environment, error) ||
        !create_image(VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_TYPE_2D, kIrradianceSize,
                      kIrradianceSize, 6, 1,
                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                      prepared.irradiance, error) ||
        !create_image(VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_TYPE_2D, kPrefilteredSize,
                      kPrefilteredSize, 6, kPrefilteredMipCount,
                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                      prepared.prefiltered, error) ||
        !create_face_views(prepared.environment, environment_views, error) ||
        !create_face_views(prepared.irradiance, irradiance_views, error) ||
        !create_face_views(prepared.prefiltered, prefiltered_views, error)) {
        fail();
        return false;
    }

    update_descriptors(source, prepared.environment);
    const bool submitted = submit(
        "environment precompute",
        [&](VkCommandBuffer command_buffer) {
            if (lut_created) {
                record_brdf_lut(command_buffer);
            }
            record_source_upload(command_buffer, source, staging.buffer, image, blittable);
            record_environment(command_buffer, prepared.environment, environment_views, source);
            record_irradiance(command_buffer, prepared.irradiance, irradiance_views);
            record_prefiltered(command_buffer, prepared.prefiltered, prefiltered_views);
        },
        error);
    if (!submitted) {
        fail();
        return false;
    }

    destroy_face_views(environment_views);
    destroy_face_views(irradiance_views);
    destroy_face_views(prefiltered_views);
    destroy_image(source);
    destroy_buffer(staging);

    release(scene_id);
    prepared_.emplace(scene_id, std::move(prepared));

    const std::chrono::duration<double, std::milli> elapsed =
        std::chrono::steady_clock::now() - start;
    std::ostringstream message;
    message << "environment precompute: " << std::fixed << std::setprecision(3) << elapsed.count()
            << " ms";
    Logger().info(message.str());
    return true;
}

bool EnvironmentBaker::submit(const char* operation,
                              const std::function<void(VkCommandBuffer)>& record,
                              std::string& error) {
    VkResult result = vkResetCommandBuffer(command_buffer_, 0);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkResetCommandBuffer", result);
        return false;
    }
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    result = vkBeginCommandBuffer(command_buffer_, &begin);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkBeginCommandBuffer", result);
        return false;
    }
    record(command_buffer_);
    result = vkEndCommandBuffer(command_buffer_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkEndCommandBuffer", result);
        return false;
    }

    VkFenceCreateInfo fence_info{};
    fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    VkFence fence = VK_NULL_HANDLE;
    result = vkCreateFence(device_, &fence_info, nullptr, &fence);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateFence", result);
        return false;
    }
    VkSubmitInfo submit_info{};
    submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit_info.commandBufferCount = 1;
    submit_info.pCommandBuffers = &command_buffer_;
    result = vkQueueSubmit(queue_, 1, &submit_info, fence);
    if (result != VK_SUCCESS) {
        error = vk_failure(operation, result);
        vkDestroyFence(device_, fence, nullptr);
        return false;
    }
    result = vkWaitForFences(device_, 1, &fence, VK_TRUE, UINT64_MAX);
    vkDestroyFence(device_, fence, nullptr);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkWaitForFences", result);
        return false;
    }
    return true;
}

void EnvironmentBaker::update_descriptors(const GpuImage& source, const GpuImage& environment) {
    VkDescriptorImageInfo source_info{};
    source_info.sampler = source_sampler_;
    source_info.imageView = source.view;
    source_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkDescriptorImageInfo cube_info{};
    cube_info.sampler = cube_sampler_;
    cube_info.imageView = environment.view;
    cube_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkWriteDescriptorSet writes[2]{};
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = equirect_set_;
    writes[0].dstBinding = 0;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[0].pImageInfo = &source_info;
    writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[1].dstSet = cube_set_;
    writes[1].dstBinding = 0;
    writes[1].descriptorCount = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[1].pImageInfo = &cube_info;
    vkUpdateDescriptorSets(device_, 2, writes, 0, nullptr);
}

namespace {

void render_face(VkCommandBuffer command_buffer, VkPipeline pipeline,
                 VkPipelineLayout pipeline_layout, VkDescriptorSet descriptor, VkImageView view,
                 const IblPushConstants& push) {
    const auto size = static_cast<std::uint32_t>(push.output_size);
    VkRenderingAttachmentInfo color_attachment{};
    color_attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    color_attachment.imageView = view;
    color_attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

    VkRenderingInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea = {{0, 0}, {size, size}};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &color_attachment;
    vkCmdBeginRendering(command_buffer, &rendering);

    VkViewport viewport{};
    viewport.x = 0.0F;
    viewport.y = 0.0F;
    viewport.width = static_cast<float>(size);
    viewport.height = static_cast<float>(size);
    viewport.minDepth = 0.0F;
    viewport.maxDepth = 1.0F;
    VkRect2D scissor{};
    scissor.extent = {size, size};
    vkCmdSetViewport(command_buffer, 0, 1, &viewport);
    vkCmdSetScissor(command_buffer, 0, 1, &scissor);

    vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    if (descriptor != VK_NULL_HANDLE) {
        vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout, 0,
                                1, &descriptor, 0, nullptr);
    }
    vkCmdPushConstants(command_buffer, pipeline_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(push), &push);
    vkCmdDraw(command_buffer, 3, 1, 0, 0);
    vkCmdEndRendering(command_buffer);
}

}  // namespace

void EnvironmentBaker::record_brdf_lut(VkCommandBuffer command_buffer) {
    transition_image(command_buffer, brdf_lut_.image, VK_IMAGE_LAYOUT_UNDEFINED,
                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0,
                     1, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                     VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    const IblPushConstants push{0, static_cast<std::int32_t>(kBrdfLutSize), 0, 0, 0.0F};
    render_face(command_buffer, brdf_pipeline_, lut_layout_, VK_NULL_HANDLE, brdf_lut_.view, push);
    transition_image(command_buffer, brdf_lut_.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0,
                     1, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                     VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
}

void EnvironmentBaker::record_source_upload(VkCommandBuffer command_buffer, const GpuImage& source,
                                            VkBuffer staging, const asset::FloatImage& pixels,
                                            bool blittable) {
    transition_image(command_buffer, source.image, VK_IMAGE_LAYOUT_UNDEFINED,
                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1, 0,
                     VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                     VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy copy{};
    copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copy.imageSubresource.layerCount = 1;
    copy.imageExtent = {pixels.width, pixels.height, 1};
    vkCmdCopyBufferToImage(command_buffer, staging, source.image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);

    if (blittable && source.mips > 1) {
        transition_image(command_buffer, source.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0,
                         1, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        std::uint32_t previous_width = pixels.width;
        std::uint32_t previous_height = pixels.height;
        for (std::uint32_t level = 1; level < source.mips; ++level) {
            const std::uint32_t width = std::max(1U, previous_width / 2U);
            const std::uint32_t height = std::max(1U, previous_height / 2U);
            transition_image(command_buffer, source.image, VK_IMAGE_LAYOUT_UNDEFINED,
                             VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, level,
                             1, 0, 1, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                             VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
            VkImageBlit blit{};
            blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            blit.srcSubresource.mipLevel = level - 1;
            blit.srcSubresource.layerCount = 1;
            blit.srcOffsets[1] = {static_cast<std::int32_t>(previous_width),
                                  static_cast<std::int32_t>(previous_height), 1};
            blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            blit.dstSubresource.mipLevel = level;
            blit.dstSubresource.layerCount = 1;
            blit.dstOffsets[1] = {static_cast<std::int32_t>(width),
                                  static_cast<std::int32_t>(height), 1};
            vkCmdBlitImage(command_buffer, source.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           source.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                           VK_FILTER_LINEAR);
            if (level + 1 < source.mips) {
                transition_image(command_buffer, source.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                 VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
                                 level, 1, 0, 1, VK_ACCESS_TRANSFER_WRITE_BIT,
                                 VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 VK_PIPELINE_STAGE_TRANSFER_BIT);
            }
            previous_width = width;
            previous_height = height;
        }
        for (std::uint32_t level = 0; level < source.mips; ++level) {
            const VkImageLayout old_layout = level + 1 < source.mips
                                                 ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
                                                 : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            const VkAccessFlags old_access = level + 1 < source.mips ? VK_ACCESS_TRANSFER_READ_BIT
                                                                     : VK_ACCESS_TRANSFER_WRITE_BIT;
            transition_image(command_buffer, source.image, old_layout,
                             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
                             level, 1, 0, 1, old_access, VK_ACCESS_SHADER_READ_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        }
    } else {
        transition_image(command_buffer, source.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1,
                         0, 1, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    }
}

void EnvironmentBaker::record_environment(VkCommandBuffer command_buffer,
                                          const GpuImage& environment,
                                          const std::vector<VkImageView>& views,
                                          const GpuImage& source) {
    transition_image(command_buffer, environment.image, VK_IMAGE_LAYOUT_UNDEFINED,
                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 0,
                     environment.mips, 0, 6, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                     VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                     VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    for (std::uint32_t level = 0; level < environment.mips; ++level) {
        const std::uint32_t size = std::max(1U, kEnvironmentSize >> level);
        for (std::uint32_t face = 0; face < 6; ++face) {
            const IblPushConstants push{static_cast<std::int32_t>(face),
                                        static_cast<std::int32_t>(size),
                                        static_cast<std::int32_t>(source.width),
                                        static_cast<std::int32_t>(source.height), 0.0F};
            render_face(command_buffer, equirect_pipeline_, textured_layout_, equirect_set_,
                        views[level * 6U + face], push);
        }
    }
    transition_image(command_buffer, environment.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 0,
                     environment.mips, 0, 6, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                     VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
}

void EnvironmentBaker::record_irradiance(VkCommandBuffer command_buffer, const GpuImage& irradiance,
                                         const std::vector<VkImageView>& views) {
    transition_image(command_buffer, irradiance.image, VK_IMAGE_LAYOUT_UNDEFINED,
                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0,
                     6, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                     VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    for (std::uint32_t face = 0; face < 6; ++face) {
        const IblPushConstants push{static_cast<std::int32_t>(face),
                                    static_cast<std::int32_t>(kIrradianceSize),
                                    static_cast<std::int32_t>(kEnvironmentSize),
                                    static_cast<std::int32_t>(kEnvironmentSize), 0.0F};
        render_face(command_buffer, irradiance_pipeline_, textured_layout_, cube_set_, views[face],
                    push);
    }
    transition_image(command_buffer, irradiance.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0,
                     6, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                     VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
}

void EnvironmentBaker::record_prefiltered(VkCommandBuffer command_buffer,
                                          const GpuImage& prefiltered,
                                          const std::vector<VkImageView>& views) {
    transition_image(command_buffer, prefiltered.image, VK_IMAGE_LAYOUT_UNDEFINED,
                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 0,
                     prefiltered.mips, 0, 6, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                     VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                     VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    for (std::uint32_t level = 0; level < prefiltered.mips; ++level) {
        const std::uint32_t size = std::max(1U, kPrefilteredSize >> level);
        const float roughness = prefiltered.mips > 1 ? static_cast<float>(level) /
                                                           static_cast<float>(prefiltered.mips - 1)
                                                     : 0.0F;
        for (std::uint32_t face = 0; face < 6; ++face) {
            const IblPushConstants push{static_cast<std::int32_t>(face),
                                        static_cast<std::int32_t>(size),
                                        static_cast<std::int32_t>(kEnvironmentSize),
                                        static_cast<std::int32_t>(kEnvironmentSize), roughness};
            render_face(command_buffer, prefilter_pipeline_, textured_layout_, cube_set_,
                        views[level * 6U + face], push);
        }
    }
    transition_image(command_buffer, prefiltered.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 0,
                     prefiltered.mips, 0, 6, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                     VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
}

void EnvironmentBaker::destroy_image(GpuImage& image) noexcept {
    if (device_ != VK_NULL_HANDLE) {
        if (image.view != VK_NULL_HANDLE) {
            vkDestroyImageView(device_, image.view, nullptr);
        }
        if (image.image != VK_NULL_HANDLE) {
            vkDestroyImage(device_, image.image, nullptr);
        }
        if (image.memory != VK_NULL_HANDLE) {
            vkFreeMemory(device_, image.memory, nullptr);
        }
    }
    image = GpuImage{};
}

void EnvironmentBaker::destroy_buffer(Buffer& buffer) noexcept {
    if (device_ != VK_NULL_HANDLE) {
        if (buffer.buffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(device_, buffer.buffer, nullptr);
        }
        if (buffer.memory != VK_NULL_HANDLE) {
            vkFreeMemory(device_, buffer.memory, nullptr);
        }
    }
    buffer = Buffer{};
}

void EnvironmentBaker::destroy_prepared(Prepared& prepared) noexcept {
    destroy_image(prepared.environment);
    destroy_image(prepared.irradiance);
    destroy_image(prepared.prefiltered);
}

void EnvironmentBaker::destroy_face_views(std::vector<VkImageView>& views) noexcept {
    if (device_ != VK_NULL_HANDLE) {
        for (VkImageView& view : views) {
            if (view != VK_NULL_HANDLE) {
                vkDestroyImageView(device_, view, nullptr);
                view = VK_NULL_HANDLE;
            }
        }
    }
    views.clear();
}

void EnvironmentBaker::destroy_pipelines() noexcept {
    if (device_ != VK_NULL_HANDLE) {
        const VkPipeline pipelines[] = {equirect_pipeline_, irradiance_pipeline_,
                                        prefilter_pipeline_, brdf_pipeline_};
        for (VkPipeline pipeline : pipelines) {
            if (pipeline != VK_NULL_HANDLE) {
                vkDestroyPipeline(device_, pipeline, nullptr);
            }
        }
        if (textured_layout_ != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(device_, textured_layout_, nullptr);
        }
        if (lut_layout_ != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(device_, lut_layout_, nullptr);
        }
    }
    equirect_pipeline_ = VK_NULL_HANDLE;
    irradiance_pipeline_ = VK_NULL_HANDLE;
    prefilter_pipeline_ = VK_NULL_HANDLE;
    brdf_pipeline_ = VK_NULL_HANDLE;
    textured_layout_ = VK_NULL_HANDLE;
    lut_layout_ = VK_NULL_HANDLE;
}

void EnvironmentBaker::release(std::uint64_t scene_id) noexcept {
    const auto iterator = prepared_.find(scene_id);
    if (iterator == prepared_.end()) {
        return;
    }
    destroy_prepared(iterator->second);
    prepared_.erase(iterator);
}

void EnvironmentBaker::release_all() noexcept {
    for (auto& [scene_id, prepared] : prepared_) {
        static_cast<void>(scene_id);
        destroy_prepared(prepared);
    }
    prepared_.clear();
}

void EnvironmentBaker::destroy(VkDevice device) noexcept {
    const VkDevice target = device != VK_NULL_HANDLE ? device : device_;
    if (target != VK_NULL_HANDLE) {
        // The image and pipeline cleanup helpers use the stored device.
        device_ = target;
        release_all();
        destroy_image(brdf_lut_);
        destroy_pipelines();
        if (descriptor_pool_ != VK_NULL_HANDLE) {
            vkDestroyDescriptorPool(target, descriptor_pool_, nullptr);
        }
        if (set_layout_ != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(target, set_layout_, nullptr);
        }
        if (source_sampler_ != VK_NULL_HANDLE) {
            vkDestroySampler(target, source_sampler_, nullptr);
        }
        if (cube_sampler_ != VK_NULL_HANDLE) {
            vkDestroySampler(target, cube_sampler_, nullptr);
        }
        if (lut_sampler_ != VK_NULL_HANDLE) {
            vkDestroySampler(target, lut_sampler_, nullptr);
        }
        if (command_pool_ != VK_NULL_HANDLE) {
            vkDestroyCommandPool(target, command_pool_, nullptr);
        }
    }
    brdf_lut_ = GpuImage{};
    equirect_pipeline_ = VK_NULL_HANDLE;
    irradiance_pipeline_ = VK_NULL_HANDLE;
    prefilter_pipeline_ = VK_NULL_HANDLE;
    brdf_pipeline_ = VK_NULL_HANDLE;
    textured_layout_ = VK_NULL_HANDLE;
    lut_layout_ = VK_NULL_HANDLE;
    descriptor_pool_ = VK_NULL_HANDLE;
    equirect_set_ = VK_NULL_HANDLE;
    cube_set_ = VK_NULL_HANDLE;
    set_layout_ = VK_NULL_HANDLE;
    source_sampler_ = VK_NULL_HANDLE;
    cube_sampler_ = VK_NULL_HANDLE;
    lut_sampler_ = VK_NULL_HANDLE;
    command_pool_ = VK_NULL_HANDLE;
    command_buffer_ = VK_NULL_HANDLE;
    max_image_dimension_ = 0;
    queue_family_ = 0;
    queue_ = VK_NULL_HANDLE;
    physical_device_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
}

}  // namespace aurora::detail
