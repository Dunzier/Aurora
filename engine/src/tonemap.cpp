#include "tonemap.hpp"

#include "tonemap_frag_spirv.hpp"
#include "tonemap_vert_spirv.hpp"

#include <cstddef>
#include <cstdint>

#include "vulkan_common.hpp"

namespace aurora::detail {
namespace {

constexpr std::uint32_t kSrgbTransferConstant = 0;

struct ToneMapPushConstants {
    float exposure;
    float bloom_intensity;
};
static_assert(sizeof(ToneMapPushConstants) == 2 * sizeof(float),
              "the tone-mapping push constants must match the shader block");

}  // namespace

bool ToneMapper::create(VkDevice device, VkFormat color_format, VkImageView hdr_view,
                        VkImageView bloom_view, std::string& error) {
    destroy(device);
    if (device == VK_NULL_HANDLE) {
        error = "the tone mapper requires a device";
        return false;
    }
    if (color_format == VK_FORMAT_UNDEFINED || hdr_view == VK_NULL_HANDLE ||
        bloom_view == VK_NULL_HANDLE) {
        error = "cannot create the tone mapper without a color format, HDR view, and bloom view";
        return false;
    }
    device_ = device;
    color_format_ = color_format;

    VkSamplerCreateInfo sampler_info{};
    sampler_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler_info.magFilter = VK_FILTER_LINEAR;
    sampler_info.minFilter = VK_FILTER_LINEAR;
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.maxLod = 0.0F;
    VkResult result = vkCreateSampler(device_, &sampler_info, nullptr, &sampler_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateSampler", result);
        destroy(device);
        return false;
    }

    VkDescriptorSetLayoutBinding bindings[2]{};
    for (std::uint32_t index = 0; index < 2; ++index) {
        bindings[index].binding = index;
        bindings[index].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bindings[index].descriptorCount = 1;
        bindings[index].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo set_layout_info{};
    set_layout_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    set_layout_info.bindingCount = 2;
    set_layout_info.pBindings = bindings;
    result = vkCreateDescriptorSetLayout(device_, &set_layout_info, nullptr, &set_layout_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateDescriptorSetLayout", result);
        destroy(device);
        return false;
    }

    VkDescriptorPoolSize pool_size{};
    pool_size.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    pool_size.descriptorCount = 2;
    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = 1;
    pool_info.poolSizeCount = 1;
    pool_info.pPoolSizes = &pool_size;
    result = vkCreateDescriptorPool(device_, &pool_info, nullptr, &descriptor_pool_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateDescriptorPool", result);
        destroy(device);
        return false;
    }

    VkDescriptorSetAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocation.descriptorPool = descriptor_pool_;
    allocation.descriptorSetCount = 1;
    allocation.pSetLayouts = &set_layout_;
    result = vkAllocateDescriptorSets(device_, &allocation, &descriptor_set_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkAllocateDescriptorSets", result);
        destroy(device);
        return false;
    }
    if (!write_descriptor(hdr_view, bloom_view, error)) {
        destroy(device);
        return false;
    }

    VkPushConstantRange push_range{};
    push_range.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    push_range.offset = 0;
    push_range.size = sizeof(ToneMapPushConstants);
    VkPipelineLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout_info.setLayoutCount = 1;
    layout_info.pSetLayouts = &set_layout_;
    layout_info.pushConstantRangeCount = 1;
    layout_info.pPushConstantRanges = &push_range;
    result = vkCreatePipelineLayout(device_, &layout_info, nullptr, &pipeline_layout_);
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

bool ToneMapper::recreate_swapchain(VkFormat color_format, VkImageView hdr_view,
                                    VkImageView bloom_view, std::string& error) {
    if (device_ == VK_NULL_HANDLE || descriptor_set_ == VK_NULL_HANDLE) {
        error = "the tone mapper is not initialized";
        return false;
    }
    if (!write_descriptor(hdr_view, bloom_view, error)) {
        return false;
    }
    if (pipeline_ == VK_NULL_HANDLE || color_format != color_format_) {
        destroy_pipeline();
        color_format_ = color_format;
        if (!create_pipeline(error)) {
            return false;
        }
    }
    return true;
}

bool ToneMapper::render(VkCommandBuffer command_buffer, float exposure, float bloom_intensity,
                        VkExtent2D extent, std::string& error) const {
    if (command_buffer == VK_NULL_HANDLE || pipeline_ == VK_NULL_HANDLE ||
        pipeline_layout_ == VK_NULL_HANDLE || descriptor_set_ == VK_NULL_HANDLE) {
        error = "the tone mapper is not initialized";
        return false;
    }
    if (extent.width == 0 || extent.height == 0) {
        error = "the tone-mapping pass requires a non-empty extent";
        return false;
    }

    VkViewport viewport{};
    viewport.x = 0.0F;
    viewport.y = 0.0F;
    viewport.width = static_cast<float>(extent.width);
    viewport.height = static_cast<float>(extent.height);
    viewport.minDepth = 0.0F;
    viewport.maxDepth = 1.0F;
    VkRect2D scissor{};
    scissor.extent = extent;
    vkCmdSetViewport(command_buffer, 0, 1, &viewport);
    vkCmdSetScissor(command_buffer, 0, 1, &scissor);
    vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_, 0, 1,
                            &descriptor_set_, 0, nullptr);
    const ToneMapPushConstants constants{exposure, bloom_intensity};
    vkCmdPushConstants(command_buffer, pipeline_layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(constants), &constants);
    vkCmdDraw(command_buffer, 3, 1, 0, 0);
    return true;
}

void ToneMapper::destroy(VkDevice device) noexcept {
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
    descriptor_set_ = VK_NULL_HANDLE;
    set_layout_ = VK_NULL_HANDLE;
    sampler_ = VK_NULL_HANDLE;
    color_format_ = VK_FORMAT_UNDEFINED;
    device_ = VK_NULL_HANDLE;
}

bool ToneMapper::write_descriptor(VkImageView hdr_view, VkImageView bloom_view,
                                  std::string& error) {
    if (descriptor_set_ == VK_NULL_HANDLE || sampler_ == VK_NULL_HANDLE) {
        error = "the tone mapper is not initialized";
        return false;
    }
    if (hdr_view == VK_NULL_HANDLE || bloom_view == VK_NULL_HANDLE) {
        error = "the tone mapper requires the HDR and bloom views";
        return false;
    }

    VkDescriptorImageInfo image_infos[2]{};
    image_infos[0].sampler = sampler_;
    image_infos[0].imageView = hdr_view;
    image_infos[0].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    image_infos[1].sampler = sampler_;
    image_infos[1].imageView = bloom_view;
    image_infos[1].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkWriteDescriptorSet writes[2]{};
    for (std::uint32_t index = 0; index < 2; ++index) {
        writes[index].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[index].dstSet = descriptor_set_;
        writes[index].dstBinding = index;
        writes[index].descriptorCount = 1;
        writes[index].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[index].pImageInfo = &image_infos[index];
    }
    vkUpdateDescriptorSets(device_, 2, writes, 0, nullptr);
    return true;
}

bool ToneMapper::create_pipeline(std::string& error) {
    if (device_ == VK_NULL_HANDLE || color_format_ == VK_FORMAT_UNDEFINED ||
        pipeline_layout_ == VK_NULL_HANDLE) {
        error = "cannot create the tone-mapping pipeline without a device and layout";
        return false;
    }
    if (kTonemapVertexShaderSize % 4 != 0 || kTonemapFragmentShaderSize % 4 != 0) {
        error = "embedded tone-mapping SPIR-V modules are not 4-byte aligned in size";
        return false;
    }

    VkShaderModule vertex_module =
        create_shader_module(device_, kTonemapVertexShader, kTonemapVertexShaderSize, error);
    if (vertex_module == VK_NULL_HANDLE) {
        return false;
    }
    VkShaderModule fragment_module =
        create_shader_module(device_, kTonemapFragmentShader, kTonemapFragmentShaderSize, error);
    if (fragment_module == VK_NULL_HANDLE) {
        vkDestroyShaderModule(device_, vertex_module, nullptr);
        return false;
    }

    // An sRGB swapchain attachment encodes stored colour; every other format
    // gets the transfer from the shader.
    const std::uint32_t apply_srgb_transfer = is_srgb_format(color_format_) ? 0U : 1U;
    VkSpecializationMapEntry specialization_entry{};
    specialization_entry.constantID = kSrgbTransferConstant;
    specialization_entry.offset = 0;
    specialization_entry.size = sizeof(apply_srgb_transfer);
    VkSpecializationInfo specialization{};
    specialization.mapEntryCount = 1;
    specialization.pMapEntries = &specialization_entry;
    specialization.dataSize = sizeof(apply_srgb_transfer);
    specialization.pData = &apply_srgb_transfer;

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertex_module;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragment_module;
    stages[1].pName = "main";
    stages[1].pSpecializationInfo = &specialization;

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

    VkPipelineRenderingCreateInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &color_format_;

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

void ToneMapper::destroy_pipeline() noexcept {
    if (device_ != VK_NULL_HANDLE && pipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, pipeline_, nullptr);
    }
    pipeline_ = VK_NULL_HANDLE;
}

}  // namespace aurora::detail
