#include "vulkan_scene.hpp"

#include "scene_frag_spirv.hpp"
#include "scene_lights.hpp"
#include "scene_vert_spirv.hpp"
#include "shadow_frag_spirv.hpp"
#include "shadow_vert_spirv.hpp"

#include <aurora/log.hpp>

#include "vulkan_common.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <limits>
#include <utility>

namespace aurora::detail {
namespace {

struct FrameLight {
    Vec4 direction;
    Vec4 color;
};

struct FrameUniforms {
    Mat4 view;
    Mat4 projection;
    Vec4 camera_position;
    Vec4 light_count;
    FrameLight lights[8];
    Mat4 cascade_view_projection[4];
    Vec4 cascade_splits;
    Vec4 cascade_texel_size;
    Vec4 shadow_params;  // x = enabled, y = caster light index, z = 1 / map size
    // x = environment enabled, y = intensity, z = rotation, w = max
    // Prefiltered environment map LOD.
    Vec4 environment_params;
};

static_assert(sizeof(FrameUniforms) == 736, "the frame uniform block must match the shader");
static_assert(sizeof(FrameUniforms::lights) / sizeof(FrameUniforms::lights[0]) ==
                  detail::ViewLights::kMaxDirectionalLights,
              "the frame block must carry every view light");

struct MaterialUniforms {
    Vec4 base_color_factor;
    Vec4 emissive_factor;
    float metallic_factor = 1.0F;
    float roughness_factor = 1.0F;
    float normal_scale = 1.0F;
    float occlusion_strength = 1.0F;
    float alpha_cutoff = 0.5F;
    std::uint32_t flags = 0;
};

static_assert(sizeof(MaterialUniforms) == 56, "the material uniform block must match the shader");

struct PushConstants {
    Mat4 model;
};

static_assert(sizeof(PushConstants) == 64, "push constants must match the shader block");

struct ShadowPushConstants {
    Mat4 model;
    std::uint32_t cascade = 0;
};

static_assert(sizeof(ShadowPushConstants) == 68,
              "the shadow push constants must match the shader block");
static_assert(kCascadeCount == 4,
              "the frame uniforms and scene shaders carry exactly four cascades");
static_assert(ShadowMap::kLayerCount == kCascadeCount,
              "the shadow map carries one layer per cascade");
static_assert(sizeof(aurora::asset::LoadedVertex) == 72,
              "the vertex layout must stay tightly packed");

constexpr std::uint32_t kMaterialMaskAlpha = 1U << 0U;
constexpr std::uint32_t kMaterialBaseUv1 = 1U << 1U;
constexpr std::uint32_t kMaterialMetallicRoughnessUv1 = 1U << 2U;
constexpr std::uint32_t kMaterialNormalUv1 = 1U << 3U;
constexpr std::uint32_t kMaterialOcclusionUv1 = 1U << 4U;
constexpr std::uint32_t kMaterialEmissiveUv1 = 1U << 5U;

void transition_image(VkCommandBuffer command_buffer, VkImage image, VkImageLayout old_layout,
                      VkImageLayout new_layout, VkImageAspectFlags aspect, std::uint32_t base_level,
                      std::uint32_t level_count, VkAccessFlags source_access,
                      VkAccessFlags destination_access, VkPipelineStageFlags source_stage,
                      VkPipelineStageFlags destination_stage, std::uint32_t layer_count = 1) {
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
    barrier.subresourceRange.layerCount = layer_count;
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

bool SceneRenderer::create(VkPhysicalDevice physical_device, VkDevice device, VkQueue queue,
                           std::uint32_t queue_family, VkFormat hdr_format, VkFormat depth_format,
                           VkSampleCountFlagBits samples, const ShadowMap& shadow,
                           std::string& error) {
    physical_device_ = physical_device;
    device_ = device;
    queue_ = queue;
    queue_family_ = queue_family;
    hdr_format_ = hdr_format;
    depth_format_ = depth_format;
    samples_ = samples;
    shadow_ = shadow;

    if (!create_descriptor_layouts(error)) {
        return false;
    }
    if (!create_command_resources(error)) {
        return false;
    }
    if (!create_frame_uniforms(error)) {
        return false;
    }
    if (!create_pipelines(error)) {
        return false;
    }
    if (!create_shadow_pipelines(error)) {
        return false;
    }
    if (!create_default_textures(error)) {
        return false;
    }
    return true;
}

bool SceneRenderer::create_descriptor_layouts(std::string& error) {
    VkDescriptorSetLayoutBinding frame_bindings[2]{};
    frame_bindings[0].binding = 0;
    frame_bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    frame_bindings[0].descriptorCount = 1;
    frame_bindings[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    frame_bindings[1].binding = 1;
    frame_bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    frame_bindings[1].descriptorCount = 1;
    frame_bindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo frame_info{};
    frame_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    frame_info.bindingCount = 2;
    frame_info.pBindings = frame_bindings;
    VkResult result = vkCreateDescriptorSetLayout(device_, &frame_info, nullptr, &frame_layout_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateDescriptorSetLayout", result);
        return false;
    }

    VkDescriptorSetLayoutBinding material_bindings[6]{};
    material_bindings[0].binding = 0;
    material_bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    material_bindings[0].descriptorCount = 1;
    material_bindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    for (std::uint32_t binding = 1; binding < 6; ++binding) {
        material_bindings[binding].binding = binding;
        material_bindings[binding].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        material_bindings[binding].descriptorCount = 1;
        material_bindings[binding].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }

    VkDescriptorSetLayoutCreateInfo material_info{};
    material_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    material_info.bindingCount = 6;
    material_info.pBindings = material_bindings;
    result = vkCreateDescriptorSetLayout(device_, &material_info, nullptr, &material_layout_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateDescriptorSetLayout", result);
        return false;
    }

    // The environment set samples the Irradiance map, the Prefiltered
    // environment map, and the BRDF LUT.
    VkDescriptorSetLayoutBinding environment_bindings[3]{};
    for (std::uint32_t binding = 0; binding < 3; ++binding) {
        environment_bindings[binding].binding = binding;
        environment_bindings[binding].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        environment_bindings[binding].descriptorCount = 1;
        environment_bindings[binding].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo environment_info{};
    environment_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    environment_info.bindingCount = 3;
    environment_info.pBindings = environment_bindings;
    result = vkCreateDescriptorSetLayout(device_, &environment_info, nullptr, &environment_layout_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateDescriptorSetLayout", result);
        return false;
    }

    const VkDescriptorSetLayout layouts[] = {frame_layout_, material_layout_, environment_layout_};
    VkPushConstantRange push_range{};
    push_range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    push_range.offset = 0;
    push_range.size = sizeof(PushConstants);

    VkPipelineLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout_info.setLayoutCount = 3;
    layout_info.pSetLayouts = layouts;
    layout_info.pushConstantRangeCount = 1;
    layout_info.pPushConstantRanges = &push_range;
    result = vkCreatePipelineLayout(device_, &layout_info, nullptr, &pipeline_layout_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreatePipelineLayout", result);
        return false;
    }

    // Room for a scene's materials plus the frame, shadow, and Environment
    // sets for every frame in flight.
    constexpr std::uint32_t kMaterialCapacity = 4096;
    constexpr std::uint32_t kMaterialTextureCount = 5;
    VkDescriptorPoolSize sizes[2]{};
    sizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    sizes[0].descriptorCount = kMaterialCapacity + kFramesInFlight;
    sizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sizes[1].descriptorCount = kMaterialCapacity * kMaterialTextureCount + kFramesInFlight +
                               kFramesInFlight * kEnvironmentBindingCount;

    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pool_info.maxSets = kMaterialCapacity + 2 * kFramesInFlight;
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
        VkResult result = vkAllocateDescriptorSets(device_, &allocation, &frame_sets_[index]);
        if (result != VK_SUCCESS) {
            error = vk_failure("vkAllocateDescriptorSets", result);
            return false;
        }
        allocation.pSetLayouts = &environment_layout_;
        result = vkAllocateDescriptorSets(device_, &allocation, &environment_sets_[index]);
        if (result != VK_SUCCESS) {
            error = vk_failure("vkAllocateDescriptorSets", result);
            return false;
        }

        VkDescriptorBufferInfo buffer_info{};
        buffer_info.buffer = frame_uniforms_[index].buffer;
        buffer_info.offset = 0;
        buffer_info.range = sizeof(FrameUniforms);
        VkDescriptorImageInfo shadow_info{};
        shadow_info.sampler = shadow_.sampler;
        shadow_info.imageView = shadow_.view;
        shadow_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkWriteDescriptorSet writes[2]{};
        writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstSet = frame_sets_[index];
        writes[0].dstBinding = 0;
        writes[0].descriptorCount = 1;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[0].pBufferInfo = &buffer_info;
        writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1].dstSet = frame_sets_[index];
        writes[1].dstBinding = 1;
        writes[1].descriptorCount = 1;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[1].pImageInfo = &shadow_info;
        vkUpdateDescriptorSets(device_, 2, writes, 0, nullptr);
    }
    return true;
}

bool SceneRenderer::create_pipelines(std::string& error) {
    if (hdr_format_ == VK_FORMAT_UNDEFINED || depth_format_ == VK_FORMAT_UNDEFINED) {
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
    VkVertexInputAttributeDescription attributes[6]{};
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
    attributes[3].location = 3;
    attributes[3].binding = 0;
    attributes[3].format = VK_FORMAT_R32G32B32_SFLOAT;
    attributes[3].offset = offsetof(aurora::asset::LoadedVertex, normal);
    attributes[4].location = 4;
    attributes[4].binding = 0;
    attributes[4].format = VK_FORMAT_R32G32B32A32_SFLOAT;
    attributes[4].offset = offsetof(aurora::asset::LoadedVertex, tangent);
    attributes[5].location = 5;
    attributes[5].binding = 0;
    attributes[5].format = VK_FORMAT_R32G32_SFLOAT;
    attributes[5].offset = offsetof(aurora::asset::LoadedVertex, uv1);

    VkPipelineVertexInputStateCreateInfo vertex_input{};
    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertex_input.vertexBindingDescriptionCount = 1;
    vertex_input.pVertexBindingDescriptions = &binding;
    vertex_input.vertexAttributeDescriptionCount = 6;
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
    multisampling.rasterizationSamples = samples_;

    // Opaque geometry must match the multisampled depth image's sample count;
    // the shadow pipelines keep their own single-sample state.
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
    rendering.pColorAttachmentFormats = &hdr_format_;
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

bool SceneRenderer::recreate_pipelines(VkSampleCountFlagBits samples, std::string& error) {
    if (samples == samples_ && cull_pipeline_ != VK_NULL_HANDLE) {
        return true;
    }
    destroy_pipelines();
    samples_ = samples;
    return create_pipelines(error);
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

bool SceneRenderer::create_shadow_pipelines(std::string& error) {
    if (shadow_.format == VK_FORMAT_UNDEFINED) {
        error = "cannot create shadow pipelines without a shadow format";
        return false;
    }
    if (kShadowVertexShaderSize % 4 != 0 || kShadowFragmentShaderSize % 4 != 0) {
        error = "embedded shadow SPIR-V modules are not 4-byte aligned in size";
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
    if (!create_module(kShadowVertexShader, kShadowVertexShaderSize, vertex_module)) {
        return false;
    }
    if (!create_module(kShadowFragmentShader, kShadowFragmentShaderSize, fragment_module)) {
        vkDestroyShaderModule(device_, vertex_module, nullptr);
        return false;
    }

    const VkDescriptorSetLayout set_layouts[] = {frame_layout_, material_layout_};
    VkPushConstantRange push_range{};
    push_range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    push_range.offset = 0;
    push_range.size = sizeof(ShadowPushConstants);
    VkPipelineLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout_info.setLayoutCount = 2;
    layout_info.pSetLayouts = set_layouts;
    layout_info.pushConstantRangeCount = 1;
    layout_info.pPushConstantRanges = &push_range;
    VkResult result =
        vkCreatePipelineLayout(device_, &layout_info, nullptr, &shadow_pipeline_layout_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreatePipelineLayout", result);
        vkDestroyShaderModule(device_, vertex_module, nullptr);
        vkDestroyShaderModule(device_, fragment_module, nullptr);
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
    VkVertexInputAttributeDescription attributes[5]{};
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
    attributes[3].location = 3;
    attributes[3].binding = 0;
    attributes[3].format = VK_FORMAT_R32G32B32_SFLOAT;
    attributes[3].offset = offsetof(aurora::asset::LoadedVertex, normal);
    attributes[4].location = 5;
    attributes[4].binding = 0;
    attributes[4].format = VK_FORMAT_R32G32_SFLOAT;
    attributes[4].offset = offsetof(aurora::asset::LoadedVertex, uv1);

    VkPipelineVertexInputStateCreateInfo vertex_input{};
    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertex_input.vertexBindingDescriptionCount = 1;
    vertex_input.pVertexBindingDescriptions = &binding;
    vertex_input.vertexAttributeDescriptionCount = 5;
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
    rasterisation.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterisation.lineWidth = 1.0F;
    rasterisation.depthBiasEnable = VK_TRUE;
    rasterisation.depthBiasConstantFactor = 1.25F;
    rasterisation.depthBiasSlopeFactor = 1.75F;

    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo depth_stencil{};
    depth_stencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth_stencil.depthTestEnable = VK_TRUE;
    depth_stencil.depthWriteEnable = VK_TRUE;
    depth_stencil.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

    VkPipelineColorBlendStateCreateInfo color_blend{};
    color_blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;

    const VkDynamicState dynamic_states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamic_states;

    VkPipelineRenderingCreateInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.colorAttachmentCount = 0;
    rendering.depthAttachmentFormat = shadow_.format;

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
        info.layout = shadow_pipeline_layout_;
        const VkResult create_result =
            vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
        if (create_result != VK_SUCCESS) {
            error = vk_failure("vkCreateGraphicsPipelines", create_result);
            return false;
        }
        return true;
    };

    const bool culled = build_pipeline(VK_CULL_MODE_BACK_BIT, shadow_cull_pipeline_);
    const bool two_sided = culled && build_pipeline(VK_CULL_MODE_NONE, shadow_no_cull_pipeline_);
    vkDestroyShaderModule(device_, vertex_module, nullptr);
    vkDestroyShaderModule(device_, fragment_module, nullptr);
    if (!two_sided) {
        destroy_shadow_pipelines();
        return false;
    }
    return true;
}

void SceneRenderer::destroy_shadow_pipelines() noexcept {
    if (device_ != VK_NULL_HANDLE) {
        if (shadow_cull_pipeline_ != VK_NULL_HANDLE) {
            vkDestroyPipeline(device_, shadow_cull_pipeline_, nullptr);
        }
        if (shadow_no_cull_pipeline_ != VK_NULL_HANDLE) {
            vkDestroyPipeline(device_, shadow_no_cull_pipeline_, nullptr);
        }
        if (shadow_pipeline_layout_ != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(device_, shadow_pipeline_layout_, nullptr);
        }
    }
    shadow_cull_pipeline_ = VK_NULL_HANDLE;
    shadow_no_cull_pipeline_ = VK_NULL_HANDLE;
    shadow_pipeline_layout_ = VK_NULL_HANDLE;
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
    const std::uint32_t memory_type =
        find_memory_type(physical_device_, requirements.memoryTypeBits, properties);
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

    VkAccessFlags destination_access = VK_ACCESS_INDEX_READ_BIT;
    VkPipelineStageFlags destination_stage = VK_PIPELINE_STAGE_VERTEX_INPUT_BIT;
    if ((usage & VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT) != 0) {
        destination_access = VK_ACCESS_UNIFORM_READ_BIT;
        destination_stage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    } else if ((usage & VK_BUFFER_USAGE_VERTEX_BUFFER_BIT) != 0) {
        destination_access = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT;
    }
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

bool SceneRenderer::create_image_memory(VkFormat format, std::uint32_t width, std::uint32_t height,
                                        std::uint32_t layers, std::uint32_t mips,
                                        VkImageUsageFlags usage, GpuTexture& texture,
                                        std::string& error) {
    VkImageCreateInfo image_info{};
    image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    image_info.flags = layers == 6
                           ? static_cast<VkImageCreateFlags>(VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT)
                           : static_cast<VkImageCreateFlags>(0);
    image_info.imageType = VK_IMAGE_TYPE_2D;
    image_info.format = format;
    image_info.extent = {width, height, 1};
    image_info.mipLevels = mips;
    image_info.arrayLayers = layers;
    image_info.samples = VK_SAMPLE_COUNT_1_BIT;
    image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
    image_info.usage = usage;
    image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkResult result = vkCreateImage(device_, &image_info, nullptr, &texture.image);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateImage", result);
        return false;
    }
    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device_, texture.image, &requirements);
    const std::uint32_t memory_type = find_memory_type(
        physical_device_, requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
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
    return true;
}

bool SceneRenderer::create_image_view(VkFormat format, std::uint32_t layers, std::uint32_t mips,
                                      GpuTexture& texture, std::string& error) {
    VkImageViewCreateInfo view_info{};
    view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view_info.image = texture.image;
    view_info.viewType = layers == 6 ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = format;
    view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    view_info.subresourceRange.levelCount = mips;
    view_info.subresourceRange.layerCount = layers;
    const VkResult result = vkCreateImageView(device_, &view_info, nullptr, &texture.view);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateImageView", result);
        return false;
    }
    return true;
}

bool SceneRenderer::create_texture(const asset::Image& image, const asset::SamplerState& sampler,
                                   VkFormat format, GpuTexture& texture, std::string& error) {
    if (image.empty()) {
        error = "cannot upload an empty image";
        return false;
    }
    VkFormatProperties format_properties{};
    vkGetPhysicalDeviceFormatProperties(physical_device_, format, &format_properties);
    const VkFormatFeatureFlags required = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                          VK_FORMAT_FEATURE_TRANSFER_DST_BIT |
                                          VK_FORMAT_FEATURE_TRANSFER_SRC_BIT;
    if ((format_properties.optimalTilingFeatures & required) != required) {
        error = "the device cannot sample the required texture format";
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

    if (!create_image_memory(format, image.width, image.height, 1, levels,
                             VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                 VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                             texture, error)) {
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
    VkResult result = vkMapMemory(device_, staging.memory, 0, pixel_bytes, 0, &mapped);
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

    if (!create_image_view(format, 1, levels, texture, error)) {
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

    return true;
}

void SceneRenderer::destroy_texture(GpuTexture& texture) noexcept {
    if (device_ != VK_NULL_HANDLE) {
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
    for (GpuTexture& texture : scene.srgb_textures) {
        destroy_texture(texture);
    }
    for (GpuTexture& texture : scene.linear_textures) {
        destroy_texture(texture);
    }
    for (GpuMaterial& material : scene.materials) {
        if (device_ != VK_NULL_HANDLE) {
            if (material.descriptor != VK_NULL_HANDLE && descriptor_pool_ != VK_NULL_HANDLE) {
                vkFreeDescriptorSets(device_, descriptor_pool_, 1, &material.descriptor);
            }
            if (material.uniforms.buffer != VK_NULL_HANDLE) {
                vkDestroyBuffer(device_, material.uniforms.buffer, nullptr);
            }
            if (material.uniforms.memory != VK_NULL_HANDLE) {
                vkFreeMemory(device_, material.uniforms.memory, nullptr);
            }
        }
    }
    scene = GpuScene{};
}

bool SceneRenderer::create_black_cube(std::string& error) {
    // A black cube keeps the Environment descriptor set valid for Scenes with
    // no Environment; the shader skips sampling it when lighting is disabled.
    constexpr VkFormat kFormat = VK_FORMAT_R8G8B8A8_UNORM;
    GpuTexture& texture = default_black_cube_;
    if (!create_image_memory(kFormat, 1, 1, 6, 1,
                             VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, texture,
                             error)) {
        return false;
    }
    if (!create_image_view(kFormat, 6, 1, texture, error)) {
        destroy_texture(texture);
        return false;
    }

    VkSamplerCreateInfo sampler_info{};
    sampler_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler_info.magFilter = VK_FILTER_LINEAR;
    sampler_info.minFilter = VK_FILTER_LINEAR;
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.maxLod = 0.0F;
    VkResult result = vkCreateSampler(device_, &sampler_info, nullptr, &texture.sampler);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateSampler", result);
        destroy_texture(texture);
        return false;
    }

    const bool cleared = submit(
        "clear default environment cube",
        [&](VkCommandBuffer command_buffer) {
            transition_image(command_buffer, texture.image, VK_IMAGE_LAYOUT_UNDEFINED,
                             VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1,
                             0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 6);
            VkClearColorValue black{};
            VkImageSubresourceRange range{};
            range.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            range.levelCount = 1;
            range.layerCount = 6;
            vkCmdClearColorImage(command_buffer, texture.image,
                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
            transition_image(command_buffer, texture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 0,
                             1, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             6);
        },
        error);
    if (!cleared) {
        destroy_texture(texture);
        return false;
    }
    return true;
}

bool SceneRenderer::create_default_textures(std::string& error) {
    asset::SamplerState sampler;
    sampler.min_filter = asset::FilterMode::Linear;
    sampler.mag_filter = asset::FilterMode::Linear;
    sampler.mipmap = asset::MipmapMode::None;
    const auto make = [&](std::initializer_list<std::uint8_t> pixels, VkFormat format,
                          GpuTexture& texture) {
        asset::Image image;
        image.width = 1;
        image.height = 1;
        image.pixels.assign(pixels.begin(), pixels.end());
        return create_texture(image, sampler, format, texture, error);
    };
    return make({255, 255, 255, 255}, VK_FORMAT_R8G8B8A8_SRGB, default_white_srgb_) &&
           make({255, 255, 255, 255}, VK_FORMAT_R8G8B8A8_UNORM, default_white_linear_) &&
           make({128, 128, 255, 255}, VK_FORMAT_R8G8B8A8_UNORM, default_flat_normal_) &&
           create_black_cube(error);
}

std::array<SceneRenderer::MaterialSlot, 5>
SceneRenderer::material_slots(const asset::LoadedMaterial& material) const noexcept {
    return {{
        {&material.base_color_texture, &default_white_srgb_, kMaterialBaseUv1},
        {&material.metallic_roughness_texture, &default_white_linear_,
         kMaterialMetallicRoughnessUv1},
        {&material.normal_texture, &default_flat_normal_, kMaterialNormalUv1},
        {&material.occlusion_texture, &default_white_linear_, kMaterialOcclusionUv1},
        {&material.emissive_texture, &default_white_srgb_, kMaterialEmissiveUv1},
    }};
}

bool SceneRenderer::create_material(VkDescriptorSet material_set,
                                    const asset::LoadedMaterial& material, const GpuScene& gpu,
                                    VkBuffer uniform_buffer, std::string& error) {
    const auto choose_texture = [&](const asset::LoadedTextureRef& reference,
                                    const GpuTexture& fallback) -> const GpuTexture* {
        if (reference.has_texture && reference.texture < gpu.srgb_textures.size()) {
            const std::vector<GpuTexture>& variants =
                reference.color_space == asset::TextureColorSpace::Srgb ? gpu.srgb_textures
                                                                        : gpu.linear_textures;
            if (variants[reference.texture].view != VK_NULL_HANDLE) {
                return &variants[reference.texture];
            }
        }
        return &fallback;
    };
    const std::array<MaterialSlot, 5> slots = material_slots(material);
    const GpuTexture* textures[5]{};
    for (std::size_t index = 0; index < slots.size(); ++index) {
        textures[index] = choose_texture(*slots[index].reference, *slots[index].fallback);
    }
    for (const GpuTexture* texture : textures) {
        if (texture->view == VK_NULL_HANDLE || texture->sampler == VK_NULL_HANDLE) {
            error = "a material texture is not available";
            return false;
        }
    }

    VkDescriptorBufferInfo buffer_info{};
    buffer_info.buffer = uniform_buffer;
    buffer_info.offset = 0;
    buffer_info.range = sizeof(MaterialUniforms);

    VkDescriptorImageInfo image_infos[5]{};
    for (std::size_t index = 0; index < 5; ++index) {
        image_infos[index].sampler = textures[index]->sampler;
        image_infos[index].imageView = textures[index]->view;
        image_infos[index].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }

    VkWriteDescriptorSet writes[6]{};
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = material_set;
    writes[0].dstBinding = 0;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    writes[0].pBufferInfo = &buffer_info;
    for (std::size_t index = 0; index < 5; ++index) {
        VkWriteDescriptorSet& write = writes[index + 1];
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = material_set;
        write.dstBinding = static_cast<std::uint32_t>(index + 1);
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &image_infos[index];
    }
    vkUpdateDescriptorSets(device_, 6, writes, 0, nullptr);
    return true;
}

bool SceneRenderer::upload_scene(const asset::LoadedScene& scene, std::uint64_t scene_id,
                                 std::string& error) {
    if (scenes_.find(scene_id) != scenes_.end()) {
        release_scene(scene_id);
    }
    GpuScene gpu;
    gpu.srgb_textures.resize(scene.textures.size());
    gpu.linear_textures.resize(scene.textures.size());
    std::vector<bool> needs_srgb(scene.textures.size(), false);
    std::vector<bool> needs_linear(scene.textures.size(), false);
    const auto mark = [&](const asset::LoadedTextureRef& reference) {
        if (!reference.has_texture || reference.texture >= scene.textures.size()) {
            return;
        }
        if (reference.color_space == asset::TextureColorSpace::Srgb) {
            needs_srgb[reference.texture] = true;
        } else {
            needs_linear[reference.texture] = true;
        }
    };
    for (const asset::LoadedMaterial& material : scene.materials) {
        for (const MaterialSlot& slot : material_slots(material)) {
            mark(*slot.reference);
        }
    }
    for (std::size_t index = 0; index < scene.textures.size(); ++index) {
        const asset::LoadedTexture& texture = scene.textures[index];
        if (needs_srgb[index] &&
            !create_texture(texture.image, texture.sampler, VK_FORMAT_R8G8B8A8_SRGB,
                            gpu.srgb_textures[index], error)) {
            destroy_gpu_scene(gpu);
            return false;
        }
        if (needs_linear[index] &&
            !create_texture(texture.image, texture.sampler, VK_FORMAT_R8G8B8A8_UNORM,
                            gpu.linear_textures[index], error)) {
            destroy_gpu_scene(gpu);
            return false;
        }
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
    gpu.materials.resize(scene.materials.size());
    for (std::size_t index = 0; index < scene.materials.size(); ++index) {
        const asset::LoadedMaterial& material = scene.materials[index];
        MaterialUniforms uniforms;
        uniforms.base_color_factor = material.base_color;
        uniforms.emissive_factor = {material.emissive.x, material.emissive.y, material.emissive.z,
                                    0.0F};
        uniforms.metallic_factor = material.metallic;
        uniforms.roughness_factor = material.roughness;
        uniforms.normal_scale = material.normal_scale;
        uniforms.occlusion_strength = material.occlusion_strength;
        uniforms.alpha_cutoff = material.alpha_cutoff;
        if (material.alpha_mode == asset::AlphaMode::Mask) {
            uniforms.flags |= kMaterialMaskAlpha;
        }
        for (const MaterialSlot& slot : material_slots(material)) {
            if (slot.reference->tex_coord == 1) {
                uniforms.flags |= slot.uv1_flag;
            }
        }

        GpuMaterial& uploaded = gpu.materials[index];
        if (!upload_buffer(&uniforms, sizeof(uniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, 0,
                           uploaded.uniforms, error)) {
            destroy_gpu_scene(gpu);
            return false;
        }
        VkDescriptorSetAllocateInfo allocation{};
        allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        allocation.descriptorPool = descriptor_pool_;
        allocation.descriptorSetCount = 1;
        allocation.pSetLayouts = &material_layout_;
        const VkResult result =
            vkAllocateDescriptorSets(device_, &allocation, &uploaded.descriptor);
        if (result != VK_SUCCESS) {
            error = vk_failure("vkAllocateDescriptorSets", result);
            destroy_gpu_scene(gpu);
            return false;
        }
        if (!create_material(uploaded.descriptor, material, gpu, uploaded.uniforms.buffer, error)) {
            destroy_gpu_scene(gpu);
            return false;
        }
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

void SceneRenderer::write_environment_descriptors(std::uint32_t frame_index,
                                                  const IblLighting& lighting) {
    const bool attached = lighting.maps.valid();
    VkDescriptorImageInfo images[kEnvironmentBindingCount]{};
    images[0].sampler = attached ? lighting.maps.cube_sampler : default_black_cube_.sampler;
    images[0].imageView = attached ? lighting.maps.irradiance : default_black_cube_.view;
    images[1].sampler = attached ? lighting.maps.cube_sampler : default_black_cube_.sampler;
    images[1].imageView = attached ? lighting.maps.prefiltered : default_black_cube_.view;
    images[2].sampler = attached ? lighting.maps.lut_sampler : default_white_linear_.sampler;
    images[2].imageView = attached ? lighting.maps.brdf_lut : default_white_linear_.view;
    for (VkDescriptorImageInfo& image : images) {
        image.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }

    VkWriteDescriptorSet writes[kEnvironmentBindingCount]{};
    for (std::uint32_t binding = 0; binding < kEnvironmentBindingCount; ++binding) {
        VkWriteDescriptorSet& write = writes[binding];
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = environment_sets_[frame_index];
        write.dstBinding = binding;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &images[binding];
    }
    vkUpdateDescriptorSets(device_, kEnvironmentBindingCount, writes, 0, nullptr);
}

bool SceneRenderer::prepare_frame(std::uint64_t scene_id, const asset::LoadedScene& scene,
                                  std::uint32_t frame_index, VkExtent2D extent,
                                  const IblLighting& lighting, std::string& error) {
    if (frame_index >= kFramesInFlight) {
        error = "scene frame index is out of range";
        return false;
    }
    FrameState& state = frame_state_[frame_index];
    state = FrameState{};
    const auto scene_iterator = scenes_.find(scene_id);
    if (scene_iterator == scenes_.end()) {
        error = "the scene is not uploaded";
        return false;
    }
    GpuScene& gpu = scene_iterator->second;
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

    const bool environment_attached = lighting.maps.valid();
    write_environment_descriptors(frame_index, lighting);

    state.world = asset::world_transforms(scene);
    const asset::LoadedNode& camera_node =
        scene.nodes[static_cast<std::size_t>(scene.active_camera)];
    const Mat4& camera_world = state.world[static_cast<std::size_t>(scene.active_camera)];
    const Mat4 view = camera_world.inverse_affine();
    const float aspect = camera_node.camera.has_aspect_ratio
                             ? camera_node.camera.aspect_ratio
                             : static_cast<float>(extent.width) / static_cast<float>(extent.height);
    const float near_plane = std::max(camera_node.camera.znear, 1e-4F);
    const float far_plane = camera_node.camera.has_zfar ? camera_node.camera.zfar : 10000.0F;
    Mat4 projection;
    if (camera_node.camera.orthographic) {
        projection = orthographic(-camera_node.camera.xmag, camera_node.camera.xmag,
                                  -camera_node.camera.ymag, camera_node.camera.ymag,
                                  camera_node.camera.znear,
                                  camera_node.camera.has_zfar ? camera_node.camera.zfar : 1000.0F);
    } else {
        projection = perspective(camera_node.camera.yfov, aspect, near_plane, far_plane);
    }

    state.camera_ready = true;
    state.camera.world = camera_world;
    state.camera.orthographic = camera_node.camera.orthographic;
    if (!camera_node.camera.orthographic) {
        const float tan_half_fov = std::tan(camera_node.camera.yfov * 0.5F);
        state.camera.tan_half_fov_y = tan_half_fov;
        state.camera.tan_half_fov_x = tan_half_fov * aspect;
    }

    FrameUniforms uniforms{};
    uniforms.view = view;
    uniforms.projection = projection;
    const Vec3 camera_position = camera_world.transform_point(Vec3{});
    uniforms.camera_position = {camera_position.x, camera_position.y, camera_position.z, 1.0F};

    const detail::ViewLights view_lights = detail::collect_view_lights(scene);
    if (view_lights.warnings != gpu.light_warnings) {
        Logger logger;
        for (const std::string& warning : view_lights.warnings) {
            logger.warning("scene light: " + warning);
        }
        gpu.light_warnings = view_lights.warnings;
    }
    const std::size_t light_count =
        std::min(view_lights.light_nodes.size(), detail::ViewLights::kMaxDirectionalLights);
    uniforms.light_count = {static_cast<float>(light_count), 0.0F, 0.0F, 0.0F};
    for (std::size_t index = 0; index < light_count; ++index) {
        const std::size_t light_node = static_cast<std::size_t>(view_lights.light_nodes[index]);
        const Mat4& light_world = state.world[light_node];
        const Vec3 light_back{light_world[2].x, light_world[2].y, light_world[2].z};
        Vec3 direction = light_back.normalized() * -1.0F;
        if (direction.length() < 1e-5F) {
            direction = {0.0F, -1.0F, 0.0F};
        }
        uniforms.lights[index].direction = {direction.x, direction.y, direction.z, 0.0F};
        const asset::LoadedNode& light_node_data = scene.nodes[light_node];
        const Vec3 color = light_node_data.light.color * light_node_data.light.intensity;
        uniforms.lights[index].color = {color.x, color.y, color.z, 0.0F};
    }

    // The shadow caster is the first flagged light in node order, so when one
    // exists it is always inside the light array the shader receives.
    state.shadows = view_lights.shadow_light >= 0;
    int shadow_light_index = -1;
    for (std::size_t index = 0; state.shadows && index < light_count; ++index) {
        if (view_lights.light_nodes[index] == view_lights.shadow_light) {
            shadow_light_index = static_cast<int>(index);
            break;
        }
    }
    if (state.shadows) {
        const std::size_t shadow_node = static_cast<std::size_t>(view_lights.shadow_light);
        const Mat4& shadow_world = state.world[shadow_node];
        const Vec3 shadow_back{shadow_world[2].x, shadow_world[2].y, shadow_world[2].z};
        Vec3 light_direction = shadow_back.normalized() * -1.0F;
        if (light_direction.length() < 1e-5F) {
            light_direction = {0.0F, -1.0F, 0.0F};
        }
        CascadeCamera cascade_camera;
        cascade_camera.view = view;
        cascade_camera.orthographic = camera_node.camera.orthographic;
        cascade_camera.fov_y = camera_node.camera.yfov;
        cascade_camera.aspect = aspect;
        cascade_camera.xmag = camera_node.camera.xmag;
        cascade_camera.ymag = camera_node.camera.ymag;
        cascade_camera.near_plane = near_plane;
        cascade_camera.far_plane = far_plane;
        // Bounds are recomputed from the live scene: node transforms and
        // attached meshes may change after the scene is uploaded.
        const asset::SceneSphere sphere = asset::scene_sphere(scene, state.world);
        const CascadePlan cascade_plan = plan_cascaded_shadow_map(
            cascade_camera, light_direction, sphere.center, sphere.radius, ShadowMap::kSize);
        for (std::uint32_t index = 0; index < kCascadeCount; ++index) {
            uniforms.cascade_view_projection[index] = cascade_plan.cascades[index].view_projection;
        }
        uniforms.cascade_splits = {cascade_plan.cascades[0].split, cascade_plan.cascades[1].split,
                                   cascade_plan.cascades[2].split, cascade_plan.cascades[3].split};
        uniforms.cascade_texel_size = {
            cascade_plan.cascades[0].texel_size, cascade_plan.cascades[1].texel_size,
            cascade_plan.cascades[2].texel_size, cascade_plan.cascades[3].texel_size};
        uniforms.shadow_params = {1.0F, static_cast<float>(shadow_light_index),
                                  1.0F / static_cast<float>(ShadowMap::kSize), 0.0F};
    }
    uniforms.environment_params = {environment_attached ? 1.0F : 0.0F, lighting.intensity,
                                   lighting.rotation,
                                   static_cast<float>(EnvironmentBaker::kPrefilteredMipCount - 1)};
    std::memcpy(frame_uniforms_[frame_index].mapped, &uniforms, sizeof(uniforms));
    return true;
}

bool SceneRenderer::shadows_enabled(std::uint32_t frame_index) const noexcept {
    return frame_index < kFramesInFlight && frame_state_[frame_index].shadows;
}

const SkyboxCamera* SceneRenderer::skybox_camera(std::uint32_t frame_index) const noexcept {
    if (frame_index >= kFramesInFlight || !frame_state_[frame_index].camera_ready) {
        return nullptr;
    }
    return &frame_state_[frame_index].camera;
}

bool SceneRenderer::render_shadow(VkCommandBuffer command_buffer, std::uint64_t scene_id,
                                  const asset::LoadedScene& scene, std::uint32_t frame_index,
                                  std::string& error) {
    if (frame_index >= kFramesInFlight) {
        error = "scene frame index is out of range";
        return false;
    }
    if (command_buffer == VK_NULL_HANDLE || shadow_pipeline_layout_ == VK_NULL_HANDLE ||
        shadow_cull_pipeline_ == VK_NULL_HANDLE || shadow_no_cull_pipeline_ == VK_NULL_HANDLE) {
        error = "the shadow renderer is not initialized";
        return false;
    }
    FrameState& state = frame_state_[frame_index];
    if (!state.shadows) {
        return true;
    }
    const auto scene_iterator = scenes_.find(scene_id);
    if (scene_iterator == scenes_.end() || state.world.size() != scene.nodes.size()) {
        return true;
    }
    GpuScene& gpu = scene_iterator->second;

    constexpr float kShadowSize = static_cast<float>(ShadowMap::kSize);
    VkViewport viewport{};
    viewport.x = 0.0F;
    viewport.y = kShadowSize;
    viewport.width = kShadowSize;
    viewport.height = -kShadowSize;
    viewport.minDepth = 0.0F;
    viewport.maxDepth = 1.0F;
    VkRect2D scissor{};
    scissor.extent = {ShadowMap::kSize, ShadowMap::kSize};
    vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            shadow_pipeline_layout_, 0, 1, &frame_sets_[frame_index], 0, nullptr);

    for (std::uint32_t layer = 0; layer < ShadowMap::kLayerCount; ++layer) {
        VkClearValue clear{};
        clear.depthStencil = {1.0F, 0};
        VkRenderingAttachmentInfo depth_attachment{};
        depth_attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        depth_attachment.imageView = shadow_.layer_views[layer];
        depth_attachment.imageLayout = shadow_.layout;
        depth_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depth_attachment.clearValue = clear;
        VkRenderingInfo rendering{};
        rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        rendering.renderArea = {{0, 0}, {ShadowMap::kSize, ShadowMap::kSize}};
        rendering.layerCount = 1;
        rendering.pDepthAttachment = &depth_attachment;
        vkCmdBeginRendering(command_buffer, &rendering);
        vkCmdSetViewport(command_buffer, 0, 1, &viewport);
        vkCmdSetScissor(command_buffer, 0, 1, &scissor);

        VkPipeline bound_pipeline = VK_NULL_HANDLE;
        VkDescriptorSet bound_material = VK_NULL_HANDLE;
        for (std::size_t node_index = 0; node_index < scene.nodes.size(); ++node_index) {
            const asset::LoadedNode& node = scene.nodes[node_index];
            if (node.mesh < 0 || static_cast<std::size_t>(node.mesh) >= gpu.meshes.size()) {
                continue;
            }
            const asset::LoadedMesh& mesh = scene.meshes[static_cast<std::size_t>(node.mesh)];
            const GpuMesh& gpu_mesh = gpu.meshes[static_cast<std::size_t>(node.mesh)];
            const std::size_t primitive_count =
                std::min(mesh.primitives.size(), gpu_mesh.primitives.size());

            ShadowPushConstants push;
            push.model = state.world[node_index];
            push.cascade = layer;
            vkCmdPushConstants(command_buffer, shadow_pipeline_layout_, VK_SHADER_STAGE_VERTEX_BIT,
                               0, sizeof(push), &push);

            for (std::size_t primitive_index = 0; primitive_index < primitive_count;
                 ++primitive_index) {
                const asset::LoadedPrimitive& primitive = mesh.primitives[primitive_index];
                const GpuPrimitive& gpu_primitive = gpu_mesh.primitives[primitive_index];
                if (gpu_primitive.index_count == 0 ||
                    gpu_primitive.vertex.buffer == VK_NULL_HANDLE ||
                    gpu_primitive.index.buffer == VK_NULL_HANDLE) {
                    continue;
                }
                if (primitive.material >= scene.materials.size() ||
                    primitive.material >= gpu.materials.size()) {
                    error = "a scene primitive refers to a missing material";
                    return false;
                }
                const asset::LoadedMaterial& material = scene.materials[primitive.material];
                const GpuMaterial& gpu_material = gpu.materials[primitive.material];
                if (gpu_material.descriptor == VK_NULL_HANDLE) {
                    error = "a scene material is not available";
                    return false;
                }
                const VkPipeline pipeline =
                    material.double_sided ? shadow_no_cull_pipeline_ : shadow_cull_pipeline_;
                if (pipeline != bound_pipeline) {
                    vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
                    bound_pipeline = pipeline;
                }
                if (gpu_material.descriptor != bound_material) {
                    vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                            shadow_pipeline_layout_, 1, 1, &gpu_material.descriptor,
                                            0, nullptr);
                    bound_material = gpu_material.descriptor;
                }
                const VkDeviceSize offset = 0;
                vkCmdBindVertexBuffers(command_buffer, 0, 1, &gpu_primitive.vertex.buffer, &offset);
                vkCmdBindIndexBuffer(command_buffer, gpu_primitive.index.buffer, 0,
                                     VK_INDEX_TYPE_UINT32);
                vkCmdDrawIndexed(command_buffer, gpu_primitive.index_count, 1, 0, 0, 0);
            }
        }
        vkCmdEndRendering(command_buffer);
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
    GpuScene& gpu = scene_iterator->second;
    if (extent.width == 0 || extent.height == 0) {
        return true;
    }
    const std::vector<Mat4>& world = frame_state_[frame_index].world;
    if (world.size() != scene.nodes.size()) {
        return true;
    }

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
    vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_, 2, 1,
                            &environment_sets_[frame_index], 0, nullptr);

    VkPipeline bound_pipeline = VK_NULL_HANDLE;
    VkDescriptorSet bound_material = VK_NULL_HANDLE;
    for (std::size_t node_index = 0; node_index < scene.nodes.size(); ++node_index) {
        const asset::LoadedNode& node = scene.nodes[node_index];
        if (node.mesh < 0 || static_cast<std::size_t>(node.mesh) >= gpu.meshes.size()) {
            continue;
        }
        const asset::LoadedMesh& mesh = scene.meshes[static_cast<std::size_t>(node.mesh)];
        const GpuMesh& gpu_mesh = gpu.meshes[static_cast<std::size_t>(node.mesh)];
        const std::size_t primitive_count =
            std::min(mesh.primitives.size(), gpu_mesh.primitives.size());

        PushConstants push;
        push.model = world[node_index];
        vkCmdPushConstants(command_buffer, pipeline_layout_, VK_SHADER_STAGE_VERTEX_BIT, 0,
                           sizeof(push), &push);

        for (std::size_t primitive_index = 0; primitive_index < primitive_count;
             ++primitive_index) {
            const asset::LoadedPrimitive& primitive = mesh.primitives[primitive_index];
            const GpuPrimitive& gpu_primitive = gpu_mesh.primitives[primitive_index];
            if (gpu_primitive.index_count == 0 || gpu_primitive.vertex.buffer == VK_NULL_HANDLE ||
                gpu_primitive.index.buffer == VK_NULL_HANDLE) {
                continue;
            }
            if (primitive.material >= scene.materials.size() ||
                primitive.material >= gpu.materials.size()) {
                error = "a scene primitive refers to a missing material";
                return false;
            }
            const asset::LoadedMaterial& material = scene.materials[primitive.material];
            const GpuMaterial& gpu_material = gpu.materials[primitive.material];
            if (gpu_material.descriptor == VK_NULL_HANDLE) {
                error = "a scene material is not available";
                return false;
            }

            const VkPipeline pipeline = material.double_sided ? no_cull_pipeline_ : cull_pipeline_;
            if (pipeline != bound_pipeline) {
                vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
                bound_pipeline = pipeline;
            }
            if (gpu_material.descriptor != bound_material) {
                vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                        pipeline_layout_, 1, 1, &gpu_material.descriptor, 0,
                                        nullptr);
                bound_material = gpu_material.descriptor;
            }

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
        destroy_texture(default_white_srgb_);
        destroy_texture(default_white_linear_);
        destroy_texture(default_flat_normal_);
        destroy_texture(default_black_cube_);
        destroy_pipelines();
        destroy_shadow_pipelines();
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
        if (environment_layout_ != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(device, environment_layout_, nullptr);
        }
        if (material_layout_ != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(device, material_layout_, nullptr);
        }
        if (frame_layout_ != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(device, frame_layout_, nullptr);
        }
        if (command_pool_ != VK_NULL_HANDLE) {
            vkDestroyCommandPool(device, command_pool_, nullptr);
        }
    }
    default_white_srgb_ = GpuTexture{};
    default_white_linear_ = GpuTexture{};
    default_flat_normal_ = GpuTexture{};
    default_black_cube_ = GpuTexture{};
    frame_uniforms_ = {};
    frame_sets_ = {};
    environment_sets_ = {};
    descriptor_pool_ = VK_NULL_HANDLE;
    pipeline_layout_ = VK_NULL_HANDLE;
    frame_layout_ = VK_NULL_HANDLE;
    material_layout_ = VK_NULL_HANDLE;
    environment_layout_ = VK_NULL_HANDLE;
    command_pool_ = VK_NULL_HANDLE;
    command_buffer_ = VK_NULL_HANDLE;
    shadow_ = ShadowMap{};
    depth_format_ = VK_FORMAT_UNDEFINED;
    hdr_format_ = VK_FORMAT_UNDEFINED;
    samples_ = VK_SAMPLE_COUNT_1_BIT;
    physical_device_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
    queue_ = VK_NULL_HANDLE;
    queue_family_ = 0;
}

}  // namespace aurora::detail
