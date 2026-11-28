#include "vulkan_scene.hpp"

#include "scene_frag_spirv.hpp"
#include "scene_vert_spirv.hpp"

#include "vulkan_common.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <functional>
#include <limits>
#include <utility>

namespace aurora::detail {
namespace {

struct FrameUniforms {
    Mat4 view_proj;
};

struct PushConstants {
    Mat4 model;
    Vec4 base_color_factor;
    float alpha_cutoff;
    std::uint32_t flags;
};

static_assert(sizeof(PushConstants) == 88, "push constants must match the shader block");
static_assert(sizeof(aurora::asset::LoadedVertex) == 36,
              "the vertex layout must stay tightly packed");

constexpr std::uint32_t kFlagHasTexture = 1U;
constexpr std::uint32_t kFlagMaskAlpha = 2U;

void transition_image(VkCommandBuffer command_buffer, VkImage image, VkImageLayout old_layout,
                      VkImageLayout new_layout, VkImageAspectFlags aspect, std::uint32_t base_level,
                      std::uint32_t level_count, VkAccessFlags source_access,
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
    barrier.subresourceRange.layerCount = 1;
    barrier.srcAccessMask = source_access;
    barrier.dstAccessMask = destination_access;
    vkCmdPipelineBarrier(command_buffer, source_stage, destination_stage, 0, 0, nullptr, 0, nullptr,
                         1, &barrier);
}

void buffer_barrier(VkCommandBuffer command_buffer, VkBuffer buffer, VkAccessFlags source_access,
                    VkAccessFlags destination_access, VkPipelineStageFlags source_stage,
                    VkPipelineStageFlags destination_stage) {
    VkBufferMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    barrier.srcAccessMask = source_access;
    barrier.dstAccessMask = destination_access;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.buffer = buffer;
    barrier.offset = 0;
    barrier.size = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(command_buffer, source_stage, destination_stage, 0, 0, nullptr, 1,
                         &barrier, 0, nullptr);
}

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

VkSamplerAddressMode address_mode(aurora::asset::WrapMode mode) {
    switch (mode) {
        case aurora::asset::WrapMode::ClampToEdge:
            return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        case aurora::asset::WrapMode::MirroredRepeat:
            return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
        case aurora::asset::WrapMode::Repeat:
        default:
            return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    }
}

VkFilter filter_mode(aurora::asset::FilterMode mode) {
    return mode == aurora::asset::FilterMode::Nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
}

VkSamplerMipmapMode mipmap_mode(aurora::asset::MipmapMode mode) {
    return mode == aurora::asset::MipmapMode::Nearest ? VK_SAMPLER_MIPMAP_MODE_NEAREST
                                                      : VK_SAMPLER_MIPMAP_MODE_LINEAR;
}

}  // namespace

std::uint32_t SceneRenderer::find_memory_type(std::uint32_t type_bits,
                                              VkMemoryPropertyFlags properties) const {
    VkPhysicalDeviceMemoryProperties memory_properties{};
    vkGetPhysicalDeviceMemoryProperties(physical_device_, &memory_properties);
    for (std::uint32_t index = 0; index < memory_properties.memoryTypeCount; ++index) {
        if ((type_bits & (1U << index)) != 0 &&
            (memory_properties.memoryTypes[index].propertyFlags & properties) == properties) {
            return index;
        }
    }
    return std::numeric_limits<std::uint32_t>::max();
}

bool SceneRenderer::create(VkPhysicalDevice physical_device, VkDevice device, VkQueue queue,
                           std::uint32_t queue_family, VkFormat color_format, VkExtent2D extent,
                           std::string& error) {
    physical_device_ = physical_device;
    device_ = device;
    queue_ = queue;
    queue_family_ = queue_family;
    color_format_ = color_format;
    extent_ = extent;

    if (!create_descriptor_layouts(error)) {
        return false;
    }
    if (!create_command_resources(error)) {
        return false;
    }
    if (!create_frame_uniforms(error)) {
        return false;
    }
    if (!create_depth(physical_device, device, extent, error)) {
        return false;
    }
    if (!create_pipelines(error)) {
        return false;
    }
    if (!create_default_texture(error)) {
        return false;
    }
    return true;
}

bool SceneRenderer::create_descriptor_layouts(std::string& error) {
    VkDescriptorSetLayoutBinding frame_binding{};
    frame_binding.binding = 0;
    frame_binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    frame_binding.descriptorCount = 1;
    frame_binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutCreateInfo frame_info{};
    frame_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    frame_info.bindingCount = 1;
    frame_info.pBindings = &frame_binding;
    VkResult result = vkCreateDescriptorSetLayout(device_, &frame_info, nullptr, &frame_layout_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateDescriptorSetLayout", result);
        return false;
    }

    VkDescriptorSetLayoutBinding texture_binding{};
    texture_binding.binding = 0;
    texture_binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    texture_binding.descriptorCount = 1;
    texture_binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo texture_info{};
    texture_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    texture_info.bindingCount = 1;
    texture_info.pBindings = &texture_binding;
    result = vkCreateDescriptorSetLayout(device_, &texture_info, nullptr, &texture_layout_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateDescriptorSetLayout", result);
        return false;
    }

    const VkDescriptorSetLayout layouts[] = {frame_layout_, texture_layout_};
    VkPushConstantRange push_range{};
    push_range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    push_range.offset = 0;
    push_range.size = sizeof(PushConstants);

    VkPipelineLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout_info.setLayoutCount = 2;
    layout_info.pSetLayouts = layouts;
    layout_info.pushConstantRangeCount = 1;
    layout_info.pPushConstantRanges = &push_range;
    result = vkCreatePipelineLayout(device_, &layout_info, nullptr, &pipeline_layout_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreatePipelineLayout", result);
        return false;
    }

    VkDescriptorPoolSize sizes[2]{};
    sizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    sizes[0].descriptorCount = kFramesInFlight;
    sizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sizes[1].descriptorCount = 4096;

    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pool_info.maxSets = 4096;
    pool_info.poolSizeCount = 2;
    pool_info.pPoolSizes = sizes;
    result = vkCreateDescriptorPool(device_, &pool_info, nullptr, &descriptor_pool_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateDescriptorPool", result);
        return false;
    }
    return true;
}

bool SceneRenderer::create_command_resources(std::string& error) {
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

bool SceneRenderer::create_frame_uniforms(std::string& error) {
    for (std::uint32_t index = 0; index < kFramesInFlight; ++index) {
        if (!create_buffer(sizeof(FrameUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                               VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                           frame_uniforms_[index], error)) {
            return false;
        }
        const VkResult map_result =
            vkMapMemory(device_, frame_uniforms_[index].memory, 0, sizeof(FrameUniforms), 0,
                        &frame_uniforms_[index].mapped);
        if (map_result != VK_SUCCESS) {
            error = vk_failure("vkMapMemory", map_result);
            return false;
        }

        VkDescriptorSetAllocateInfo allocation{};
        allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        allocation.descriptorPool = descriptor_pool_;
        allocation.descriptorSetCount = 1;
        allocation.pSetLayouts = &frame_layout_;
        const VkResult result = vkAllocateDescriptorSets(device_, &allocation, &frame_sets_[index]);
        if (result != VK_SUCCESS) {
            error = vk_failure("vkAllocateDescriptorSets", result);
            return false;
        }

        VkDescriptorBufferInfo buffer_info{};
        buffer_info.buffer = frame_uniforms_[index].buffer;
        buffer_info.offset = 0;
        buffer_info.range = sizeof(FrameUniforms);
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = frame_sets_[index];
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        write.pBufferInfo = &buffer_info;
        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
    }
    return true;
}

bool SceneRenderer::create_depth(VkPhysicalDevice physical_device, VkDevice device,
                                 VkExtent2D extent, std::string& error) {
    if (extent.width == 0 || extent.height == 0) {
        error = "cannot create a depth buffer for an empty extent";
        return false;
    }
    if (depth_format_ == VK_FORMAT_UNDEFINED) {
        const VkFormat candidates[] = {VK_FORMAT_D32_SFLOAT, VK_FORMAT_D24_UNORM_S8_UINT,
                                       VK_FORMAT_D16_UNORM};
        for (VkFormat candidate : candidates) {
            VkFormatProperties properties{};
            vkGetPhysicalDeviceFormatProperties(physical_device, candidate, &properties);
            if ((properties.optimalTilingFeatures &
                 VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0) {
                depth_format_ = candidate;
                break;
            }
        }
        if (depth_format_ == VK_FORMAT_UNDEFINED) {
            error = "no supported depth attachment format was found";
            return false;
        }
    }

    VkImageCreateInfo image_info{};
    image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.format = depth_format_;
    image_info.extent = {extent.width, extent.height, 1};
    image_info.mipLevels = 1;
    image_info.arrayLayers = 1;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    image_info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkResult result = vkCreateImage(device, &image_info, nullptr, &depth_image_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateImage", result);
        return false;
    }

    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device, depth_image_, &requirements);
    const std::uint32_t memory_type =
        find_memory_type(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (memory_type == std::numeric_limits<std::uint32_t>::max()) {
        error = "no device-local memory type for the depth buffer";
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
    result = vkBindImageMemory(device, depth_image_, depth_memory_, 0);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkBindImageMemory", result);
        destroy_depth(device);
        return false;
    }

    VkImageViewCreateInfo view_info{};
    view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view_info.image = depth_image_;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = depth_format_;
    view_info.subresourceRange.aspectMask = depth_aspect(depth_format_);
    view_info.subresourceRange.levelCount = 1;
    view_info.subresourceRange.layerCount = 1;
    result = vkCreateImageView(device, &view_info, nullptr, &depth_view_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateImageView", result);
        destroy_depth(device);
        return false;
    }
    extent_ = extent;
    return true;
}

VkImageLayout SceneRenderer::depth_layout() const noexcept {
    return (depth_aspect(depth_format_) & VK_IMAGE_ASPECT_STENCIL_BIT) != 0
               ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
               : VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
}

void SceneRenderer::prepare_depth(VkCommandBuffer command_buffer) noexcept {
    if (depth_image_ == VK_NULL_HANDLE) {
        return;
    }
    transition_image(
        command_buffer, depth_image_, VK_IMAGE_LAYOUT_UNDEFINED, depth_layout(),
        depth_aspect(depth_format_), 0, 1, 0,
        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT);
}

void SceneRenderer::destroy_depth(VkDevice device) noexcept {
    if (device != VK_NULL_HANDLE) {
        if (depth_view_ != VK_NULL_HANDLE) {
            vkDestroyImageView(device, depth_view_, nullptr);
        }
        if (depth_image_ != VK_NULL_HANDLE) {
            vkDestroyImage(device, depth_image_, nullptr);
        }
        if (depth_memory_ != VK_NULL_HANDLE) {
            vkFreeMemory(device, depth_memory_, nullptr);
        }
    }
    depth_view_ = VK_NULL_HANDLE;
    depth_image_ = VK_NULL_HANDLE;
    depth_memory_ = VK_NULL_HANDLE;
}

bool SceneRenderer::create_pipelines(std::string& error) {
    if (color_format_ == VK_FORMAT_UNDEFINED || depth_format_ == VK_FORMAT_UNDEFINED) {
        error = "cannot create scene pipelines without color and depth formats";
        return false;
    }
    if (kSceneVertexShaderSize % 4 != 0 || kSceneFragmentShaderSize % 4 != 0) {
        error = "embedded SPIR-V modules are not 4-byte aligned in size";
        return false;
    }

    VkShaderModule vertex_module = VK_NULL_HANDLE;
    VkShaderModule fragment_module = VK_NULL_HANDLE;
    const auto create_module = [&](const std::uint8_t* code, std::size_t size,
                                   VkShaderModule& module) {
        VkShaderModuleCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        info.codeSize = size;
        info.pCode = reinterpret_cast<const std::uint32_t*>(code);
        const VkResult result = vkCreateShaderModule(device_, &info, nullptr, &module);
        if (result != VK_SUCCESS) {
            error = vk_failure("vkCreateShaderModule", result);
            return false;
        }
        return true;
    };
    if (!create_module(kSceneVertexShader, kSceneVertexShaderSize, vertex_module)) {
        return false;
    }
    if (!create_module(kSceneFragmentShader, kSceneFragmentShaderSize, fragment_module)) {
        vkDestroyShaderModule(device_, vertex_module, nullptr);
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

    VkVertexInputBindingDescription binding{};
    binding.binding = 0;
    binding.stride = sizeof(aurora::asset::LoadedVertex);
    binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    VkVertexInputAttributeDescription attributes[3]{};
    attributes[0].location = 0;
    attributes[0].binding = 0;
    attributes[0].format = VK_FORMAT_R32G32B32_SFLOAT;
    attributes[0].offset = offsetof(aurora::asset::LoadedVertex, position);
    attributes[1].location = 1;
    attributes[1].binding = 0;
    attributes[1].format = VK_FORMAT_R32G32_SFLOAT;
    attributes[1].offset = offsetof(aurora::asset::LoadedVertex, uv);
    attributes[2].location = 2;
    attributes[2].binding = 0;
    attributes[2].format = VK_FORMAT_R32G32B32A32_SFLOAT;
    attributes[2].offset = offsetof(aurora::asset::LoadedVertex, color);

    VkPipelineVertexInputStateCreateInfo vertex_input{};
    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertex_input.vertexBindingDescriptionCount = 1;
    vertex_input.pVertexBindingDescriptions = &binding;
    vertex_input.vertexAttributeDescriptionCount = 3;
    vertex_input.pVertexAttributeDescriptions = attributes;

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
    // glTF front faces are counter-clockwise when viewed from the front. The
    // negative viewport height matches Vulkan's Y-down clip space and keeps
    // that winding in framebuffer coordinates.
    rasterisation.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterisation.lineWidth = 1.0F;

    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo depth_stencil{};
    depth_stencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth_stencil.depthTestEnable = VK_TRUE;
    depth_stencil.depthWriteEnable = VK_TRUE;
    depth_stencil.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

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

    VkPipelineRenderingCreateInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &color_format_;
    rendering.depthAttachmentFormat = depth_format_;

    const auto build_pipeline = [&](VkCullModeFlags cull_mode, VkPipeline& pipeline) {
        VkPipelineRasterizationStateCreateInfo raster = rasterisation;
        raster.cullMode = cull_mode;
        VkGraphicsPipelineCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        info.pNext = &rendering;
        info.stageCount = 2;
        info.pStages = stages;
        info.pVertexInputState = &vertex_input;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewport_state;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &multisampling;
        info.pDepthStencilState = &depth_stencil;
        info.pColorBlendState = &color_blend;
        info.pDynamicState = &dynamic;
        info.layout = pipeline_layout_;
        const VkResult result =
            vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
        if (result != VK_SUCCESS) {
            error = vk_failure("vkCreateGraphicsPipelines", result);
            return false;
        }
        return true;
    };

    const bool culled = build_pipeline(VK_CULL_MODE_BACK_BIT, cull_pipeline_);
    const bool two_sided = culled && build_pipeline(VK_CULL_MODE_NONE, no_cull_pipeline_);
    vkDestroyShaderModule(device_, vertex_module, nullptr);
    vkDestroyShaderModule(device_, fragment_module, nullptr);
    if (!two_sided) {
        destroy_pipelines();
        return false;
    }
    return true;
}

void SceneRenderer::destroy_pipelines() noexcept {
    if (device_ != VK_NULL_HANDLE) {
        if (cull_pipeline_ != VK_NULL_HANDLE) {
            vkDestroyPipeline(device_, cull_pipeline_, nullptr);
        }
        if (no_cull_pipeline_ != VK_NULL_HANDLE) {
            vkDestroyPipeline(device_, no_cull_pipeline_, nullptr);
        }
    }
    cull_pipeline_ = VK_NULL_HANDLE;
    no_cull_pipeline_ = VK_NULL_HANDLE;
}

bool SceneRenderer::create_buffer(VkDeviceSize size, VkBufferUsageFlags usage,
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
    const std::uint32_t memory_type = find_memory_type(requirements.memoryTypeBits, properties);
    if (memory_type == std::numeric_limits<std::uint32_t>::max()) {
        error = "no suitable memory type for a scene buffer";
        vkDestroyBuffer(device_, buffer.buffer, nullptr);
        buffer.buffer = VK_NULL_HANDLE;
        return false;
    }
    VkMemoryAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = memory_type;
    result = vkAllocateMemory(device_, &allocation, nullptr, &buffer.memory);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkAllocateMemory", result);
        vkDestroyBuffer(device_, buffer.buffer, nullptr);
        buffer.buffer = VK_NULL_HANDLE;
        return false;
    }
    result = vkBindBufferMemory(device_, buffer.buffer, buffer.memory, 0);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkBindBufferMemory", result);
        vkFreeMemory(device_, buffer.memory, nullptr);
        vkDestroyBuffer(device_, buffer.buffer, nullptr);
        buffer.memory = VK_NULL_HANDLE;
        buffer.buffer = VK_NULL_HANDLE;
        return false;
    }
    return true;
}

bool SceneRenderer::submit(const char* operation,
                           const std::function<void(VkCommandBuffer)>& record, std::string& error) {
    if (command_buffer_ == VK_NULL_HANDLE) {
        error = std::string(operation) + ": no upload command buffer";
        return false;
    }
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

bool SceneRenderer::upload_buffer(const void* data, VkDeviceSize size, VkBufferUsageFlags usage,
                                  VkDeviceSize binding_offset, Buffer& buffer, std::string& error) {
    if (size == 0) {
        error = "cannot upload an empty buffer";
        return false;
    }
    if (!create_buffer(size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, buffer, error)) {
        return false;
    }
    Buffer staging;
    if (!create_buffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       staging, error)) {
        vkDestroyBuffer(device_, buffer.buffer, nullptr);
        vkFreeMemory(device_, buffer.memory, nullptr);
        buffer = Buffer{};
        return false;
    }
    void* mapped = nullptr;
    VkResult result = vkMapMemory(device_, staging.memory, 0, size, 0, &mapped);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkMapMemory", result);
        vkDestroyBuffer(device_, staging.buffer, nullptr);
        vkFreeMemory(device_, staging.memory, nullptr);
        vkDestroyBuffer(device_, buffer.buffer, nullptr);
        vkFreeMemory(device_, buffer.memory, nullptr);
        buffer = Buffer{};
        return false;
    }
    std::memcpy(mapped, data, static_cast<std::size_t>(size));
    vkUnmapMemory(device_, staging.memory);

    const VkAccessFlags destination_access = (usage & VK_BUFFER_USAGE_VERTEX_BUFFER_BIT) != 0
                                                 ? VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT
                                                 : VK_ACCESS_INDEX_READ_BIT;
    const VkPipelineStageFlags destination_stage = (usage & VK_BUFFER_USAGE_VERTEX_BUFFER_BIT) != 0
                                                       ? VK_PIPELINE_STAGE_VERTEX_INPUT_BIT
                                                       : VK_PIPELINE_STAGE_VERTEX_INPUT_BIT;
    const bool submitted = submit(
        "upload buffer",
        [&](VkCommandBuffer command_buffer) {
            VkBufferCopy copy{};
            copy.srcOffset = 0;
            copy.dstOffset = binding_offset;
            copy.size = size;
            vkCmdCopyBuffer(command_buffer, staging.buffer, buffer.buffer, 1, &copy);
            buffer_barrier(command_buffer, buffer.buffer, VK_ACCESS_TRANSFER_WRITE_BIT,
                           destination_access, VK_PIPELINE_STAGE_TRANSFER_BIT, destination_stage);
        },
        error);

    vkDestroyBuffer(device_, staging.buffer, nullptr);
    vkFreeMemory(device_, staging.memory, nullptr);
    if (!submitted) {
        vkDestroyBuffer(device_, buffer.buffer, nullptr);
        vkFreeMemory(device_, buffer.memory, nullptr);
        buffer = Buffer{};
        return false;
    }
    return true;
}

bool SceneRenderer::create_texture(const asset::Image& image, const asset::SamplerState& sampler,
                                   GpuTexture& texture, std::string& error) {
    if (image.empty()) {
        error = "cannot upload an empty image";
        return false;
    }
    VkFormatProperties format_properties{};
    vkGetPhysicalDeviceFormatProperties(physical_device_, VK_FORMAT_R8G8B8A8_SRGB,
                                        &format_properties);
    const VkFormatFeatureFlags required = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                          VK_FORMAT_FEATURE_TRANSFER_DST_BIT |
                                          VK_FORMAT_FEATURE_TRANSFER_SRC_BIT;
    if ((format_properties.optimalTilingFeatures & required) != required) {
        error = "the device cannot sample R8G8B8A8_SRGB textures";
        return false;
    }
    const bool blittable =
        (format_properties.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT) != 0 &&
        (format_properties.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT) != 0;
    const bool linear_blit = (format_properties.optimalTilingFeatures &
                              VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0;

    std::uint32_t levels = 1;
    if (blittable) {
        std::uint32_t largest = std::max(image.width, image.height);
        while (largest > 1) {
            largest /= 2;
            ++levels;
        }
    }

    VkImageCreateInfo image_info{};
    image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.format = VK_FORMAT_R8G8B8A8_SRGB;
    image_info.extent = {image.width, image.height, 1};
    image_info.mipLevels = levels;
    image_info.arrayLayers = 1;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    image_info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                       VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkResult result = vkCreateImage(device_, &image_info, nullptr, &texture.image);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateImage", result);
        return false;
    }
    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device_, texture.image, &requirements);
    const std::uint32_t memory_type =
        find_memory_type(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (memory_type == std::numeric_limits<std::uint32_t>::max()) {
        error = "no device-local memory type for a texture";
        destroy_texture(texture);
        return false;
    }
    VkMemoryAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = memory_type;
    result = vkAllocateMemory(device_, &allocation, nullptr, &texture.memory);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkAllocateMemory", result);
        destroy_texture(texture);
        return false;
    }
    result = vkBindImageMemory(device_, texture.image, texture.memory, 0);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkBindImageMemory", result);
        destroy_texture(texture);
        return false;
    }

    const VkDeviceSize pixel_bytes = static_cast<VkDeviceSize>(image.width) * image.height * 4U;
    Buffer staging;
    if (!create_buffer(pixel_bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       staging, error)) {
        destroy_texture(texture);
        return false;
    }
    void* mapped = nullptr;
    result = vkMapMemory(device_, staging.memory, 0, pixel_bytes, 0, &mapped);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkMapMemory", result);
        vkDestroyBuffer(device_, staging.buffer, nullptr);
        vkFreeMemory(device_, staging.memory, nullptr);
        destroy_texture(texture);
        return false;
    }
    std::memcpy(mapped, image.pixels.data(), static_cast<std::size_t>(pixel_bytes));
    vkUnmapMemory(device_, staging.memory);

    const bool uploaded = submit(
        "upload texture",
        [&](VkCommandBuffer command_buffer) {
            transition_image(command_buffer, texture.image, VK_IMAGE_LAYOUT_UNDEFINED,
                             VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1,
                             0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT);
            VkBufferImageCopy copy{};
            copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            copy.imageSubresource.layerCount = 1;
            copy.imageExtent = {image.width, image.height, 1};
            vkCmdCopyBufferToImage(command_buffer, staging.buffer, texture.image,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);

            if (levels > 1) {
                transition_image(command_buffer, texture.image,
                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                 VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 0,
                                 1, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                                 VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
                const VkFilter filter = linear_blit ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
                std::uint32_t previous_width = image.width;
                std::uint32_t previous_height = image.height;
                for (std::uint32_t level = 1; level < levels; ++level) {
                    const std::uint32_t width = std::max(1U, previous_width / 2U);
                    const std::uint32_t height = std::max(1U, previous_height / 2U);
                    transition_image(
                        command_buffer, texture.image, VK_IMAGE_LAYOUT_UNDEFINED,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, level, 1,
                        0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                        VK_PIPELINE_STAGE_TRANSFER_BIT);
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
                    vkCmdBlitImage(command_buffer, texture.image,
                                   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, texture.image,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, filter);
                    if (level + 1 < levels) {
                        transition_image(
                            command_buffer, texture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, level,
                            1, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
                    }
                    previous_width = width;
                    previous_height = height;
                }
                for (std::uint32_t level = 0; level < levels; ++level) {
                    const VkImageLayout old_layout = level + 1 < levels
                                                         ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
                                                         : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                    const VkAccessFlags old_access = level + 1 < levels
                                                         ? VK_ACCESS_TRANSFER_READ_BIT
                                                         : VK_ACCESS_TRANSFER_WRITE_BIT;
                    transition_image(command_buffer, texture.image, old_layout,
                                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                     VK_IMAGE_ASPECT_COLOR_BIT, level, 1, old_access,
                                     VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                     VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
                }
            } else {
                transition_image(
                    command_buffer, texture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1,
                    VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
            }
        },
        error);

    vkDestroyBuffer(device_, staging.buffer, nullptr);
    vkFreeMemory(device_, staging.memory, nullptr);
    if (!uploaded) {
        destroy_texture(texture);
        return false;
    }

    VkImageViewCreateInfo view_info{};
    view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view_info.image = texture.image;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = VK_FORMAT_R8G8B8A8_SRGB;
    view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    view_info.subresourceRange.levelCount = levels;
    view_info.subresourceRange.layerCount = 1;
    result = vkCreateImageView(device_, &view_info, nullptr, &texture.view);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateImageView", result);
        destroy_texture(texture);
        return false;
    }

    VkSamplerCreateInfo sampler_info{};
    sampler_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler_info.magFilter = filter_mode(sampler.mag_filter);
    sampler_info.minFilter = filter_mode(sampler.min_filter);
    sampler_info.mipmapMode = mipmap_mode(sampler.mipmap);
    sampler_info.addressModeU = address_mode(sampler.wrap_s);
    sampler_info.addressModeV = address_mode(sampler.wrap_t);
    sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler_info.maxLod =
        sampler.mipmap == asset::MipmapMode::None ? 0.0F : static_cast<float>(levels - 1);
    result = vkCreateSampler(device_, &sampler_info, nullptr, &texture.sampler);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateSampler", result);
        destroy_texture(texture);
        return false;
    }

    VkDescriptorSetAllocateInfo descriptor_allocation{};
    descriptor_allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    descriptor_allocation.descriptorPool = descriptor_pool_;
    descriptor_allocation.descriptorSetCount = 1;
    descriptor_allocation.pSetLayouts = &texture_layout_;
    result = vkAllocateDescriptorSets(device_, &descriptor_allocation, &texture.descriptor);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkAllocateDescriptorSets", result);
        destroy_texture(texture);
        return false;
    }

    VkDescriptorImageInfo descriptor_image{};
    descriptor_image.sampler = texture.sampler;
    descriptor_image.imageView = texture.view;
    descriptor_image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = texture.descriptor;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &descriptor_image;
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
    return true;
}

void SceneRenderer::destroy_texture(GpuTexture& texture) noexcept {
    if (device_ != VK_NULL_HANDLE) {
        if (texture.descriptor != VK_NULL_HANDLE && descriptor_pool_ != VK_NULL_HANDLE) {
            vkFreeDescriptorSets(device_, descriptor_pool_, 1, &texture.descriptor);
        }
        if (texture.sampler != VK_NULL_HANDLE) {
            vkDestroySampler(device_, texture.sampler, nullptr);
        }
        if (texture.view != VK_NULL_HANDLE) {
            vkDestroyImageView(device_, texture.view, nullptr);
        }
        if (texture.image != VK_NULL_HANDLE) {
            vkDestroyImage(device_, texture.image, nullptr);
        }
        if (texture.memory != VK_NULL_HANDLE) {
            vkFreeMemory(device_, texture.memory, nullptr);
        }
    }
    texture = GpuTexture{};
}

void SceneRenderer::destroy_gpu_scene(GpuScene& scene) noexcept {
    for (GpuMesh& mesh : scene.meshes) {
        for (GpuPrimitive& primitive : mesh.primitives) {
            if (device_ != VK_NULL_HANDLE) {
                if (primitive.vertex.buffer != VK_NULL_HANDLE) {
                    vkDestroyBuffer(device_, primitive.vertex.buffer, nullptr);
                }
                if (primitive.vertex.memory != VK_NULL_HANDLE) {
                    vkFreeMemory(device_, primitive.vertex.memory, nullptr);
                }
                if (primitive.index.buffer != VK_NULL_HANDLE) {
                    vkDestroyBuffer(device_, primitive.index.buffer, nullptr);
                }
                if (primitive.index.memory != VK_NULL_HANDLE) {
                    vkFreeMemory(device_, primitive.index.memory, nullptr);
                }
            }
        }
    }
    for (GpuTexture& texture : scene.textures) {
        destroy_texture(texture);
    }
    scene = GpuScene{};
}

bool SceneRenderer::create_default_texture(std::string& error) {
    asset::Image white;
    white.width = 1;
    white.height = 1;
    white.pixels = {255, 255, 255, 255};
    asset::SamplerState sampler;
    sampler.min_filter = asset::FilterMode::Linear;
    sampler.mag_filter = asset::FilterMode::Linear;
    sampler.mipmap = asset::MipmapMode::None;
    return create_texture(white, sampler, default_texture_, error);
}

bool SceneRenderer::upload_scene(const asset::LoadedScene& scene, std::uint64_t scene_id,
                                 std::string& error) {
    if (scenes_.find(scene_id) != scenes_.end()) {
        release_scene(scene_id);
    }
    GpuScene gpu;
    for (const asset::LoadedTexture& texture : scene.textures) {
        GpuTexture uploaded;
        if (!create_texture(texture.image, texture.sampler, uploaded, error)) {
            destroy_gpu_scene(gpu);
            return false;
        }
        gpu.textures.push_back(uploaded);
    }
    for (const asset::LoadedMesh& mesh : scene.meshes) {
        GpuMesh uploaded_mesh;
        for (const asset::LoadedPrimitive& primitive : mesh.primitives) {
            GpuPrimitive uploaded_primitive;
            uploaded_primitive.material = primitive.material;
            uploaded_primitive.index_count = static_cast<std::uint32_t>(primitive.indices.size());
            if (!upload_buffer(primitive.vertices.data(),
                               static_cast<VkDeviceSize>(primitive.vertices.size() *
                                                         sizeof(asset::LoadedVertex)),
                               VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, 0, uploaded_primitive.vertex,
                               error)) {
                destroy_gpu_scene(gpu);
                return false;
            }
            if (!upload_buffer(
                    primitive.indices.data(),
                    static_cast<VkDeviceSize>(primitive.indices.size() * sizeof(std::uint32_t)),
                    VK_BUFFER_USAGE_INDEX_BUFFER_BIT, 0, uploaded_primitive.index, error)) {
                if (device_ != VK_NULL_HANDLE) {
                    vkDestroyBuffer(device_, uploaded_primitive.vertex.buffer, nullptr);
                    vkFreeMemory(device_, uploaded_primitive.vertex.memory, nullptr);
                }
                destroy_gpu_scene(gpu);
                return false;
            }
            uploaded_mesh.primitives.push_back(uploaded_primitive);
        }
        gpu.meshes.push_back(std::move(uploaded_mesh));
    }
    scenes_.emplace(scene_id, std::move(gpu));
    return true;
}

void SceneRenderer::release_scene(std::uint64_t scene_id) noexcept {
    const auto iterator = scenes_.find(scene_id);
    if (iterator == scenes_.end()) {
        return;
    }
    destroy_gpu_scene(iterator->second);
    scenes_.erase(iterator);
}

void SceneRenderer::release_all_scenes() noexcept {
    for (auto& [id, scene] : scenes_) {
        static_cast<void>(id);
        destroy_gpu_scene(scene);
    }
    scenes_.clear();
}

bool SceneRenderer::recreate_swapchain(VkPhysicalDevice physical_device, VkDevice device,
                                       VkFormat color_format, VkExtent2D extent,
                                       std::string& error) {
    physical_device_ = physical_device;
    device_ = device;
    destroy_depth(device);
    if (!create_depth(physical_device, device, extent, error)) {
        return false;
    }
    if (color_format != color_format_ || cull_pipeline_ == VK_NULL_HANDLE ||
        no_cull_pipeline_ == VK_NULL_HANDLE) {
        destroy_pipelines();
        color_format_ = color_format;
        if (!create_pipelines(error)) {
            return false;
        }
    }
    return true;
}

bool SceneRenderer::render(VkCommandBuffer command_buffer, std::uint64_t scene_id,
                           const asset::LoadedScene& scene, std::uint32_t frame_index,
                           VkExtent2D extent, std::string& error) {
    if (frame_index >= kFramesInFlight) {
        error = "scene frame index is out of range";
        return false;
    }
    if (command_buffer == VK_NULL_HANDLE || cull_pipeline_ == VK_NULL_HANDLE ||
        no_cull_pipeline_ == VK_NULL_HANDLE || pipeline_layout_ == VK_NULL_HANDLE) {
        error = "the scene renderer is not initialized";
        return false;
    }
    const auto scene_iterator = scenes_.find(scene_id);
    if (scene_iterator == scenes_.end()) {
        return true;
    }
    const GpuScene& gpu = scene_iterator->second;
    if (scene.active_camera < 0 ||
        static_cast<std::size_t>(scene.active_camera) >= scene.nodes.size()) {
        return true;
    }
    if (extent.width == 0 || extent.height == 0) {
        return true;
    }
    if (frame_uniforms_[frame_index].mapped == nullptr) {
        error = "the scene frame uniform buffer is not mapped";
        return false;
    }

    const std::vector<Mat4> world = asset::world_transforms(scene);

    const asset::LoadedNode& camera_node =
        scene.nodes[static_cast<std::size_t>(scene.active_camera)];
    const Mat4 view = world[static_cast<std::size_t>(scene.active_camera)].inverse_affine();
    const float aspect = camera_node.camera.has_aspect_ratio
                             ? camera_node.camera.aspect_ratio
                             : static_cast<float>(extent.width) / static_cast<float>(extent.height);
    Mat4 projection;
    if (camera_node.camera.orthographic) {
        projection = orthographic(-camera_node.camera.xmag, camera_node.camera.xmag,
                                  -camera_node.camera.ymag, camera_node.camera.ymag,
                                  camera_node.camera.znear,
                                  camera_node.camera.has_zfar ? camera_node.camera.zfar : 1000.0F);
    } else {
        projection =
            perspective(camera_node.camera.yfov, aspect, std::max(camera_node.camera.znear, 1e-4F),
                        camera_node.camera.has_zfar ? camera_node.camera.zfar : 10000.0F);
    }
    FrameUniforms uniforms;
    uniforms.view_proj = projection * view;
    std::memcpy(frame_uniforms_[frame_index].mapped, &uniforms, sizeof(uniforms));

    VkViewport viewport{};
    viewport.x = 0.0F;
    viewport.y = static_cast<float>(extent.height);
    viewport.width = static_cast<float>(extent.width);
    viewport.height = -static_cast<float>(extent.height);
    viewport.minDepth = 0.0F;
    viewport.maxDepth = 1.0F;
    VkRect2D scissor{};
    scissor.extent = extent;
    vkCmdSetViewport(command_buffer, 0, 1, &viewport);
    vkCmdSetScissor(command_buffer, 0, 1, &scissor);

    vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_, 0, 1,
                            &frame_sets_[frame_index], 0, nullptr);

    VkPipeline bound_pipeline = VK_NULL_HANDLE;
    for (std::size_t node_index = 0; node_index < scene.nodes.size(); ++node_index) {
        const asset::LoadedNode& node = scene.nodes[node_index];
        if (node.mesh < 0 || static_cast<std::size_t>(node.mesh) >= gpu.meshes.size()) {
            continue;
        }
        const asset::LoadedMesh& mesh = scene.meshes[static_cast<std::size_t>(node.mesh)];
        const GpuMesh& gpu_mesh = gpu.meshes[static_cast<std::size_t>(node.mesh)];
        const std::size_t primitive_count =
            std::min(mesh.primitives.size(), gpu_mesh.primitives.size());
        for (std::size_t primitive_index = 0; primitive_index < primitive_count;
             ++primitive_index) {
            const asset::LoadedPrimitive& primitive = mesh.primitives[primitive_index];
            const GpuPrimitive& gpu_primitive = gpu_mesh.primitives[primitive_index];
            if (gpu_primitive.index_count == 0 || gpu_primitive.vertex.buffer == VK_NULL_HANDLE ||
                gpu_primitive.index.buffer == VK_NULL_HANDLE) {
                continue;
            }
            if (primitive.material >= scene.materials.size()) {
                error = "a scene primitive refers to a missing material";
                return false;
            }
            const asset::LoadedMaterial& material = scene.materials[primitive.material];

            VkDescriptorSet texture_set = default_texture_.descriptor;
            std::uint32_t flags = 0;
            if (material.has_texture && material.texture < gpu.textures.size() &&
                gpu.textures[material.texture].descriptor != VK_NULL_HANDLE) {
                texture_set = gpu.textures[material.texture].descriptor;
                flags |= kFlagHasTexture;
            }
            if (material.alpha_mode == asset::AlphaMode::Mask) {
                flags |= kFlagMaskAlpha;
            }

            const VkPipeline pipeline = material.double_sided ? no_cull_pipeline_ : cull_pipeline_;
            if (pipeline != bound_pipeline) {
                vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
                bound_pipeline = pipeline;
            }
            vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    pipeline_layout_, 1, 1, &texture_set, 0, nullptr);

            PushConstants push;
            push.model = world[node_index];
            push.base_color_factor = material.base_color;
            push.alpha_cutoff = material.alpha_cutoff;
            push.flags = flags;
            vkCmdPushConstants(command_buffer, pipeline_layout_,
                               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                               sizeof(push), &push);

            const VkDeviceSize offset = 0;
            vkCmdBindVertexBuffers(command_buffer, 0, 1, &gpu_primitive.vertex.buffer, &offset);
            vkCmdBindIndexBuffer(command_buffer, gpu_primitive.index.buffer, 0,
                                 VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(command_buffer, gpu_primitive.index_count, 1, 0, 0, 0);
        }
    }
    return true;
}

void SceneRenderer::destroy(VkDevice device) noexcept {
    release_all_scenes();
    if (device != VK_NULL_HANDLE) {
        destroy_texture(default_texture_);
        destroy_pipelines();
        for (Buffer& uniform : frame_uniforms_) {
            if (uniform.mapped != nullptr) {
                vkUnmapMemory(device, uniform.memory);
            }
            if (uniform.buffer != VK_NULL_HANDLE) {
                vkDestroyBuffer(device, uniform.buffer, nullptr);
            }
            if (uniform.memory != VK_NULL_HANDLE) {
                vkFreeMemory(device, uniform.memory, nullptr);
            }
            uniform = Buffer{};
        }
        if (descriptor_pool_ != VK_NULL_HANDLE) {
            vkDestroyDescriptorPool(device, descriptor_pool_, nullptr);
        }
        if (pipeline_layout_ != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(device, pipeline_layout_, nullptr);
        }
        if (texture_layout_ != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(device, texture_layout_, nullptr);
        }
        if (frame_layout_ != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(device, frame_layout_, nullptr);
        }
        if (command_pool_ != VK_NULL_HANDLE) {
            vkDestroyCommandPool(device, command_pool_, nullptr);
        }
        destroy_depth(device);
    }
    default_texture_ = GpuTexture{};
    frame_uniforms_ = {};
    frame_sets_ = {};
    descriptor_pool_ = VK_NULL_HANDLE;
    pipeline_layout_ = VK_NULL_HANDLE;
    frame_layout_ = VK_NULL_HANDLE;
    texture_layout_ = VK_NULL_HANDLE;
    command_pool_ = VK_NULL_HANDLE;
    command_buffer_ = VK_NULL_HANDLE;
    depth_format_ = VK_FORMAT_UNDEFINED;
    color_format_ = VK_FORMAT_UNDEFINED;
    extent_ = {};
    physical_device_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
    queue_ = VK_NULL_HANDLE;
    queue_family_ = 0;
}

}  // namespace aurora::detail
