#include "skybox.hpp"

#include "skybox_frag_spirv.hpp"
#include "skybox_vert_spirv.hpp"

#include <cstddef>
#include <cstdint>

#include "vulkan_common.hpp"

namespace aurora::detail {
namespace {

struct SkyboxPushConstants {
    Mat4 camera_world;
    Vec4 projection;  // x = tan(half fov x), y = tan(half fov y), z = orthographic
    Vec4 settings;    // x = intensity, y = rotation, z = width, w = height
};

static_assert(sizeof(SkyboxPushConstants) == 96,
              "the skybox push constants must match the shader block");

}  // namespace

bool SkyboxRenderer::create(VkDevice device, VkFormat color_format, VkFormat depth_format,
                            VkSampleCountFlagBits samples, std::string& error) {
    destroy(device);
    if (device == VK_NULL_HANDLE || color_format == VK_FORMAT_UNDEFINED ||
        depth_format == VK_FORMAT_UNDEFINED) {
        error = "cannot create the skybox renderer without a device and formats";
        return false;
    }
    device_ = device;
    color_format_ = color_format;
    depth_format_ = depth_format;
    samples_ = samples;

    VkSamplerCreateInfo sampler_info{};
    sampler_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler_info.magFilter = VK_FILTER_LINEAR;
    sampler_info.minFilter = VK_FILTER_LINEAR;
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.maxLod = VK_LOD_CLAMP_NONE;
    VkResult result = vkCreateSampler(device_, &sampler_info, nullptr, &sampler_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateSampler", result);
        destroy(device);
        return false;
    }

    VkDescriptorSetLayoutBinding binding{};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout_info.bindingCount = 1;
    layout_info.pBindings = &binding;
    result = vkCreateDescriptorSetLayout(device_, &layout_info, nullptr, &set_layout_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateDescriptorSetLayout", result);
        destroy(device);
        return false;
    }

    VkDescriptorPoolSize pool_size{};
    pool_size.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    pool_size.descriptorCount = kFramesInFlight;
    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = kFramesInFlight;
    pool_info.poolSizeCount = 1;
    pool_info.pPoolSizes = &pool_size;
    result = vkCreateDescriptorPool(device_, &pool_info, nullptr, &descriptor_pool_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateDescriptorPool", result);
        destroy(device);
        return false;
    }

    const std::array<VkDescriptorSetLayout, kFramesInFlight> layouts{set_layout_, set_layout_};
    VkDescriptorSetAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocation.descriptorPool = descriptor_pool_;
    allocation.descriptorSetCount = kFramesInFlight;
    allocation.pSetLayouts = layouts.data();
    result = vkAllocateDescriptorSets(device_, &allocation, descriptor_sets_.data());
    if (result != VK_SUCCESS) {
        error = vk_failure("vkAllocateDescriptorSets", result);
        destroy(device);
        return false;
    }

    VkPushConstantRange push_range{};
    push_range.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    push_range.offset = 0;
    push_range.size = sizeof(SkyboxPushConstants);
    VkPipelineLayoutCreateInfo pipeline_layout_info{};
    pipeline_layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipeline_layout_info.setLayoutCount = 1;
    pipeline_layout_info.pSetLayouts = &set_layout_;
    pipeline_layout_info.pushConstantRangeCount = 1;
    pipeline_layout_info.pPushConstantRanges = &push_range;
    result = vkCreatePipelineLayout(device_, &pipeline_layout_info, nullptr, &pipeline_layout_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreatePipelineLayout", result);
        destroy(device);
        return false;
    }

    if (!create_pipeline(error)) {
        destroy(device);
        return false;
    }
    return true;
}

bool SkyboxRenderer::create_pipeline(std::string& error) {
    if (device_ == VK_NULL_HANDLE || pipeline_layout_ == VK_NULL_HANDLE) {
        error = "cannot create the skybox pipeline without a device and layout";
        return false;
    }
    if (kSkyboxVertexShaderSize % 4 != 0 || kSkyboxFragmentShaderSize % 4 != 0) {
        error = "embedded skybox SPIR-V modules are not 4-byte aligned in size";
        return false;
    }
    VkShaderModule vertex_module =
        create_shader_module(device_, kSkyboxVertexShader, kSkyboxVertexShaderSize, error);
    if (vertex_module == VK_NULL_HANDLE) {
        return false;
    }
    VkShaderModule fragment_module =
        create_shader_module(device_, kSkyboxFragmentShader, kSkyboxFragmentShaderSize, error);
    if (fragment_module == VK_NULL_HANDLE) {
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
    multisampling.rasterizationSamples = samples_;

    // A Skybox fragment sits at the far plane and passes the cleared depth
    // test; depth writes stay off. The later opaque pass draws geometry over
    // the Skybox.
    VkPipelineDepthStencilStateCreateInfo depth_stencil{};
    depth_stencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth_stencil.depthTestEnable = VK_TRUE;
    depth_stencil.depthWriteEnable = VK_FALSE;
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
    info.layout = pipeline_layout_;
    const VkResult result =
        vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline_);
    vkDestroyShaderModule(device_, vertex_module, nullptr);
    vkDestroyShaderModule(device_, fragment_module, nullptr);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateGraphicsPipelines", result);
        return false;
    }
    return true;
}

bool SkyboxRenderer::render(VkCommandBuffer command_buffer, std::uint32_t frame_index,
                            VkImageView environment_view, const SkyboxCamera& camera,
                            float intensity, float rotation, VkExtent2D extent,
                            std::string& error) const {
    if (command_buffer == VK_NULL_HANDLE || pipeline_ == VK_NULL_HANDLE ||
        pipeline_layout_ == VK_NULL_HANDLE || frame_index >= kFramesInFlight) {
        error = "the skybox renderer is not initialized";
        return false;
    }
    if (environment_view == VK_NULL_HANDLE) {
        error = "the skybox pass requires an Environment view";
        return false;
    }
    if (extent.width == 0 || extent.height == 0) {
        error = "the skybox pass requires a non-empty extent";
        return false;
    }

    VkDescriptorImageInfo image_info{};
    image_info.sampler = sampler_;
    image_info.imageView = environment_view;
    image_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = descriptor_sets_[frame_index];
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image_info;
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);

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

    SkyboxPushConstants push;
    push.camera_world = camera.world;
    push.projection = {camera.tan_half_fov_x, camera.tan_half_fov_y,
                       camera.orthographic ? 1.0F : 0.0F, 0.0F};
    push.settings = {intensity, rotation, static_cast<float>(extent.width),
                     static_cast<float>(extent.height)};

    vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_, 0, 1,
                            &descriptor_sets_[frame_index], 0, nullptr);
    vkCmdPushConstants(command_buffer, pipeline_layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(push), &push);
    vkCmdDraw(command_buffer, 3, 1, 0, 0);
    return true;
}

bool SkyboxRenderer::recreate_pipeline(VkSampleCountFlagBits samples, std::string& error) {
    if (samples == samples_ && pipeline_ != VK_NULL_HANDLE) {
        return true;
    }
    destroy_pipeline();
    samples_ = samples;
    return create_pipeline(error);
}

void SkyboxRenderer::destroy_pipeline() noexcept {
    if (device_ != VK_NULL_HANDLE && pipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, pipeline_, nullptr);
    }
    pipeline_ = VK_NULL_HANDLE;
}

void SkyboxRenderer::destroy(VkDevice device) noexcept {
    if (device != VK_NULL_HANDLE) {
        destroy_pipeline();
        if (pipeline_layout_ != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(device, pipeline_layout_, nullptr);
        }
        if (descriptor_pool_ != VK_NULL_HANDLE) {
            vkDestroyDescriptorPool(device, descriptor_pool_, nullptr);
        }
        if (set_layout_ != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(device, set_layout_, nullptr);
        }
        if (sampler_ != VK_NULL_HANDLE) {
            vkDestroySampler(device, sampler_, nullptr);
        }
    }
    pipeline_ = VK_NULL_HANDLE;
    pipeline_layout_ = VK_NULL_HANDLE;
    descriptor_pool_ = VK_NULL_HANDLE;
    descriptor_sets_ = {};
    set_layout_ = VK_NULL_HANDLE;
    sampler_ = VK_NULL_HANDLE;
    color_format_ = VK_FORMAT_UNDEFINED;
    depth_format_ = VK_FORMAT_UNDEFINED;
    samples_ = VK_SAMPLE_COUNT_1_BIT;
    device_ = VK_NULL_HANDLE;
}

}  // namespace aurora::detail
