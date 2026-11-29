#include "bloom.hpp"

#include "bloom_downsample_frag_spirv.hpp"
#include "bloom_upsample_frag_spirv.hpp"
#include "bloom_vert_spirv.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include "vulkan_common.hpp"

namespace aurora::detail {
namespace {

// The fixed look: highlights above one unit of linear radiance bloom, with a
// half-unit soft knee so the threshold does not band.
constexpr float kThreshold = 1.0F;
constexpr float kKnee = 0.5F;
constexpr std::uint32_t kMaxLevels = 5;

constexpr VkPipelineStageFlags2 kColorStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
constexpr VkAccessFlags2 kColorAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
constexpr VkPipelineStageFlags2 kFragmentStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
constexpr VkAccessFlags2 kSampledAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;

struct BloomPushConstants {
    float texel_width;
    float texel_height;
    float threshold;
    float knee;
};
static_assert(sizeof(BloomPushConstants) == 16,
              "the bloom push constants must match the shader block");

VkExtent2D level_extent(VkExtent2D extent, std::uint32_t level) {
    const std::uint32_t shift = level + 1;
    return {std::max(extent.width >> shift, 1U), std::max(extent.height >> shift, 1U)};
}

std::uint32_t level_count(VkExtent2D extent) {
    // Level i is half resolution reduced i extra times, so the smallest level
    // an added level would create is extent >> (count + 1).
    std::uint32_t count = 1;
    while (count < kMaxLevels && (extent.width >> (count + 1)) >= 4 &&
           (extent.height >> (count + 1)) >= 4) {
        ++count;
    }
    return count;
}

void image_barrier(VkCommandBuffer command_buffer, VkImage image, VkImageLayout old_layout,
                   VkImageLayout new_layout, VkPipelineStageFlags2 src_stage,
                   VkAccessFlags2 src_access, VkPipelineStageFlags2 dst_stage,
                   VkAccessFlags2 dst_access) {
    VkImageMemoryBarrier2 barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    barrier.srcStageMask = src_stage;
    barrier.srcAccessMask = src_access;
    barrier.dstStageMask = dst_stage;
    barrier.dstAccessMask = dst_access;
    barrier.oldLayout = old_layout;
    barrier.newLayout = new_layout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.baseMipLevel = 0;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.baseArrayLayer = 0;
    barrier.subresourceRange.layerCount = 1;
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(command_buffer, &dependency);
}

void begin_rendering(VkCommandBuffer command_buffer, VkImageView view, VkExtent2D extent,
                     bool load) {
    VkRenderingAttachmentInfo color{};
    color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    color.imageView = view;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = load ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

    VkRenderingInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea = {{0, 0}, extent};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &color;
    vkCmdBeginRendering(command_buffer, &rendering);

    VkViewport viewport{};
    viewport.width = static_cast<float>(extent.width);
    viewport.height = static_cast<float>(extent.height);
    viewport.maxDepth = 1.0F;
    VkRect2D scissor{};
    scissor.extent = extent;
    vkCmdSetViewport(command_buffer, 0, 1, &viewport);
    vkCmdSetScissor(command_buffer, 0, 1, &scissor);
}

void write_combined_image(VkDevice device, VkDescriptorSet set, VkSampler sampler,
                          VkImageView view) {
    VkDescriptorImageInfo image_info{};
    image_info.sampler = sampler;
    image_info.imageView = view;
    image_info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = set;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image_info;
    vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
}

}  // namespace

bool BloomRenderer::create(VkPhysicalDevice physical_device, VkDevice device, VkExtent2D extent,
                           VkImageView hdr_view, std::string& error) {
    destroy(device);
    if (physical_device == VK_NULL_HANDLE || device == VK_NULL_HANDLE ||
        hdr_view == VK_NULL_HANDLE) {
        error = "cannot create the bloom renderer without a device and HDR view";
        return false;
    }
    physical_device_ = physical_device;
    device_ = device;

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

    VkDescriptorSetLayoutBinding binding{};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo set_layout_info{};
    set_layout_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    set_layout_info.bindingCount = 1;
    set_layout_info.pBindings = &binding;
    result = vkCreateDescriptorSetLayout(device_, &set_layout_info, nullptr, &set_layout_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateDescriptorSetLayout", result);
        destroy(device);
        return false;
    }

    VkPushConstantRange push_range{};
    push_range.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    push_range.offset = 0;
    push_range.size = sizeof(BloomPushConstants);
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

    if (!create_images(device_, extent, error)) {
        destroy(device);
        return false;
    }
    if (!create_descriptors(device_, hdr_view, error)) {
        destroy(device);
        return false;
    }
    if (!create_pipeline(error)) {
        destroy(device);
        return false;
    }
    return true;
}

bool BloomRenderer::recreate_swapchain(VkPhysicalDevice physical_device, VkDevice device,
                                       VkExtent2D extent, VkImageView hdr_view,
                                       std::string& error) {
    if (device_ != device || set_layout_ == VK_NULL_HANDLE) {
        return create(physical_device, device, extent, hdr_view, error);
    }
    destroy_descriptors(device);
    destroy_images(device);
    if (!create_images(device, extent, error)) {
        return false;
    }
    return create_descriptors(device, hdr_view, error);
}

void BloomRenderer::destroy(VkDevice device) noexcept {
    if (device != VK_NULL_HANDLE) {
        destroy_pipeline();
        destroy_descriptors(device);
        destroy_images(device);
        if (pipeline_layout_ != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(device, pipeline_layout_, nullptr);
        }
        if (set_layout_ != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(device, set_layout_, nullptr);
        }
        if (sampler_ != VK_NULL_HANDLE) {
            vkDestroySampler(device, sampler_, nullptr);
        }
    }
    pipeline_layout_ = VK_NULL_HANDLE;
    set_layout_ = VK_NULL_HANDLE;
    sampler_ = VK_NULL_HANDLE;
    physical_device_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
}

bool BloomRenderer::create_images(VkDevice device, VkExtent2D extent, std::string& error) {
    if (extent.width == 0 || extent.height == 0) {
        error = "cannot create the bloom mip chain for an empty extent";
        return false;
    }
    VkImageFormatProperties properties{};
    const VkResult support = vkGetPhysicalDeviceImageFormatProperties(
        physical_device_, VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, 0, &properties);
    if (support != VK_SUCCESS) {
        error = "the device cannot create the bloom mip chain";
        return false;
    }

    const std::uint32_t count = level_count(extent);
    levels_.assign(count, Level{});
    for (std::uint32_t index = 0; index < count; ++index) {
        Level& level = levels_[index];
        level.extent = level_extent(extent, index);

        VkImageCreateInfo image_info{};
        image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        image_info.imageType = VK_IMAGE_TYPE_2D;
        image_info.format = VK_FORMAT_R16G16B16A16_SFLOAT;
        image_info.extent = {level.extent.width, level.extent.height, 1};
        image_info.mipLevels = 1;
        image_info.arrayLayers = 1;
        image_info.samples = VK_SAMPLE_COUNT_1_BIT;
        image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
        image_info.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VkResult result = vkCreateImage(device, &image_info, nullptr, &level.image);
        if (result != VK_SUCCESS) {
            error = vk_failure("vkCreateImage", result);
            destroy_images(device);
            return false;
        }

        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device, level.image, &requirements);
        const std::uint32_t memory_type = find_memory_type(
            physical_device_, requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (memory_type == std::numeric_limits<std::uint32_t>::max()) {
            error = "no device-local memory type for the bloom mip chain";
            destroy_images(device);
            return false;
        }
        VkMemoryAllocateInfo allocation{};
        allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = memory_type;
        result = vkAllocateMemory(device, &allocation, nullptr, &level.memory);
        if (result != VK_SUCCESS) {
            error = vk_failure("vkAllocateMemory", result);
            destroy_images(device);
            return false;
        }
        result = vkBindImageMemory(device, level.image, level.memory, 0);
        if (result != VK_SUCCESS) {
            error = vk_failure("vkBindImageMemory", result);
            destroy_images(device);
            return false;
        }

        VkImageViewCreateInfo view_info{};
        view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view_info.image = level.image;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = VK_FORMAT_R16G16B16A16_SFLOAT;
        view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        view_info.subresourceRange.levelCount = 1;
        view_info.subresourceRange.layerCount = 1;
        result = vkCreateImageView(device, &view_info, nullptr, &level.view);
        if (result != VK_SUCCESS) {
            error = vk_failure("vkCreateImageView", result);
            destroy_images(device);
            return false;
        }
    }
    return true;
}

void BloomRenderer::destroy_images(VkDevice device) noexcept {
    if (device != VK_NULL_HANDLE) {
        for (Level& level : levels_) {
            if (level.view != VK_NULL_HANDLE) {
                vkDestroyImageView(device, level.view, nullptr);
            }
            if (level.image != VK_NULL_HANDLE) {
                vkDestroyImage(device, level.image, nullptr);
            }
            if (level.memory != VK_NULL_HANDLE) {
                vkFreeMemory(device, level.memory, nullptr);
            }
        }
    }
    levels_.clear();
}

bool BloomRenderer::create_descriptors(VkDevice device, VkImageView hdr_view, std::string& error) {
    if (sampler_ == VK_NULL_HANDLE || set_layout_ == VK_NULL_HANDLE || levels_.empty() ||
        hdr_view == VK_NULL_HANDLE) {
        error = "cannot create the bloom descriptors without the mip chain and HDR view";
        return false;
    }

    const std::uint32_t set_count = static_cast<std::uint32_t>(levels_.size() * 2);
    VkDescriptorPoolSize pool_size{};
    pool_size.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    pool_size.descriptorCount = set_count;
    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = set_count;
    pool_info.poolSizeCount = 1;
    pool_info.pPoolSizes = &pool_size;
    VkResult result = vkCreateDescriptorPool(device, &pool_info, nullptr, &descriptor_pool_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateDescriptorPool", result);
        return false;
    }

    const std::vector<VkDescriptorSetLayout> layouts(set_count, set_layout_);
    VkDescriptorSetAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocation.descriptorPool = descriptor_pool_;
    allocation.descriptorSetCount = set_count;
    allocation.pSetLayouts = layouts.data();
    std::vector<VkDescriptorSet> sets(set_count);
    result = vkAllocateDescriptorSets(device, &allocation, sets.data());
    if (result != VK_SUCCESS) {
        error = vk_failure("vkAllocateDescriptorSets", result);
        return false;
    }

    for (std::size_t index = 0; index < levels_.size(); ++index) {
        Level& level = levels_[index];
        level.downsample_set = sets[index * 2];
        level.upsample_set = sets[index * 2 + 1];
        // The first downsample reads the resolved scene image; each later one
        // reads the previous level.
        write_combined_image(device, level.downsample_set, sampler_,
                             index == 0 ? hdr_view : levels_[index - 1].view);
        // The upsample reads the next smaller level; the smallest level has no
        // upsample source.
        if (index + 1 < levels_.size()) {
            write_combined_image(device, level.upsample_set, sampler_, levels_[index + 1].view);
        }
    }
    return true;
}

void BloomRenderer::destroy_descriptors(VkDevice device) noexcept {
    if (device != VK_NULL_HANDLE && descriptor_pool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device, descriptor_pool_, nullptr);
    }
    descriptor_pool_ = VK_NULL_HANDLE;
    for (Level& level : levels_) {
        level.downsample_set = VK_NULL_HANDLE;
        level.upsample_set = VK_NULL_HANDLE;
    }
}

bool BloomRenderer::create_pipeline(std::string& error) {
    if (device_ == VK_NULL_HANDLE || pipeline_layout_ == VK_NULL_HANDLE) {
        error = "cannot create the bloom pipelines without a device and layout";
        return false;
    }
    if (kBloomVertexShaderSize % 4 != 0 || kBloomDownsampleFragmentShaderSize % 4 != 0 ||
        kBloomUpsampleFragmentShaderSize % 4 != 0) {
        error = "embedded bloom SPIR-V modules are not 4-byte aligned in size";
        return false;
    }

    VkShaderModule vertex_module =
        create_shader_module(device_, kBloomVertexShader, kBloomVertexShaderSize, error);
    if (vertex_module == VK_NULL_HANDLE) {
        return false;
    }
    VkShaderModule downsample_module = create_shader_module(
        device_, kBloomDownsampleFragmentShader, kBloomDownsampleFragmentShaderSize, error);
    if (downsample_module == VK_NULL_HANDLE) {
        vkDestroyShaderModule(device_, vertex_module, nullptr);
        return false;
    }
    VkShaderModule upsample_module = create_shader_module(device_, kBloomUpsampleFragmentShader,
                                                          kBloomUpsampleFragmentShaderSize, error);
    if (upsample_module == VK_NULL_HANDLE) {
        vkDestroyShaderModule(device_, downsample_module, nullptr);
        vkDestroyShaderModule(device_, vertex_module, nullptr);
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

    const VkDynamicState dynamic_states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamic_states;

    VkFormat color_format = VK_FORMAT_R16G16B16A16_SFLOAT;
    VkPipelineRenderingCreateInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &color_format;

    const auto build_pipeline = [&](VkShaderModule fragment_module, bool additive,
                                    VkPipeline& pipeline) {
        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vertex_module;
        stages[0].pName = "main";
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = fragment_module;
        stages[1].pName = "main";

        // The upsample adds its tent-filtered level on top of the larger
        // level's downsample; the first downsample replaces its target.
        blend_attachment.blendEnable = additive ? VK_TRUE : VK_FALSE;
        blend_attachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blend_attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blend_attachment.colorBlendOp = VK_BLEND_OP_ADD;
        blend_attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend_attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend_attachment.alphaBlendOp = VK_BLEND_OP_ADD;

        VkPipelineColorBlendStateCreateInfo color_blend{};
        color_blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        color_blend.attachmentCount = 1;
        color_blend.pAttachments = &blend_attachment;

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
            vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
        if (result != VK_SUCCESS) {
            error = vk_failure("vkCreateGraphicsPipelines", result);
            return false;
        }
        return true;
    };

    const bool downsampled = build_pipeline(downsample_module, false, downsample_pipeline_);
    const bool upsampled = downsampled && build_pipeline(upsample_module, true, upsample_pipeline_);
    vkDestroyShaderModule(device_, upsample_module, nullptr);
    vkDestroyShaderModule(device_, downsample_module, nullptr);
    vkDestroyShaderModule(device_, vertex_module, nullptr);
    if (!upsampled) {
        destroy_pipeline();
        return false;
    }
    return true;
}

void BloomRenderer::destroy_pipeline() noexcept {
    if (device_ != VK_NULL_HANDLE) {
        if (downsample_pipeline_ != VK_NULL_HANDLE) {
            vkDestroyPipeline(device_, downsample_pipeline_, nullptr);
        }
        if (upsample_pipeline_ != VK_NULL_HANDLE) {
            vkDestroyPipeline(device_, upsample_pipeline_, nullptr);
        }
    }
    downsample_pipeline_ = VK_NULL_HANDLE;
    upsample_pipeline_ = VK_NULL_HANDLE;
}

bool BloomRenderer::render(VkCommandBuffer command_buffer, VkExtent2D scene_extent,
                           std::string& error) const {
    if (command_buffer == VK_NULL_HANDLE || levels_.empty() ||
        downsample_pipeline_ == VK_NULL_HANDLE || upsample_pipeline_ == VK_NULL_HANDLE) {
        error = "the bloom renderer is not initialized";
        return false;
    }

    // A push-constant block with the texel size of the source image; callers
    // add the threshold and knee.
    const auto texel_push = [](VkExtent2D extent) {
        BloomPushConstants push{};
        push.texel_width = extent.width == 0 ? 0.0F : 1.0F / static_cast<float>(extent.width);
        push.texel_height = extent.height == 0 ? 0.0F : 1.0F / static_cast<float>(extent.height);
        return push;
    };

    // Downsample from the resolved scene image through the chain. Level zero
    // applies the soft-knee threshold; later levels only filter.
    for (std::size_t index = 0; index < levels_.size(); ++index) {
        const Level& level = levels_[index];
        if (index > 0) {
            image_barrier(command_buffer, levels_[index - 1].image,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, kColorStage, kColorAccess,
                          kFragmentStage, kSampledAccess);
        }
        // The frame graph has already made level zero a colour attachment.
        // Every other level is fully rewritten, so its previous contents are
        // discarded; the source scope orders this write after any read or
        // write by an earlier frame still in flight, which reuses the chain.
        if (index > 0) {
            image_barrier(command_buffer, level.image, VK_IMAGE_LAYOUT_UNDEFINED,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, kFragmentStage | kColorStage,
                          kSampledAccess | kColorAccess, kColorStage, kColorAccess);
        }
        begin_rendering(command_buffer, level.view, level.extent, false);
        vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, downsample_pipeline_);
        vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_,
                                0, 1, &level.downsample_set, 0, nullptr);
        BloomPushConstants push = texel_push(index == 0 ? scene_extent : levels_[index - 1].extent);
        push.threshold = index == 0 ? kThreshold : 0.0F;
        push.knee = index == 0 ? kKnee : 0.0F;
        vkCmdPushConstants(command_buffer, pipeline_layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(push), &push);
        vkCmdDraw(command_buffer, 3, 1, 0, 0);
        vkCmdEndRendering(command_buffer);
    }

    // A single level is the whole chain: the thresholded half-resolution image
    // is the bloom, and it stays a colour attachment for the graph.
    if (levels_.size() == 1) {
        return true;
    }

    // Make the smallest level readable before the first tent upsample.
    const Level& smallest = levels_.back();
    image_barrier(command_buffer, smallest.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, kColorStage, kColorAccess,
                  kFragmentStage, kSampledAccess);

    // Upsample the chain back, adding each tent-filtered level onto the larger
    // level's downsample.
    for (std::int32_t index = static_cast<std::int32_t>(levels_.size()) - 2; index >= 0; --index) {
        const auto narrow = static_cast<std::size_t>(index);
        const Level& source = levels_[narrow + 1];
        const Level& target = levels_[narrow];
        // The first source is already readable; later sources were written by
        // the previous upsample.
        if (index != static_cast<std::int32_t>(levels_.size()) - 2) {
            image_barrier(command_buffer, source.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, kColorStage, kColorAccess,
                          kFragmentStage, kSampledAccess);
        }
        image_barrier(command_buffer, target.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                      VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, kFragmentStage, kSampledAccess,
                      kColorStage, kColorAccess);
        begin_rendering(command_buffer, target.view, target.extent, true);
        vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, upsample_pipeline_);
        vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_,
                                0, 1, &target.upsample_set, 0, nullptr);
        const BloomPushConstants push = texel_push(source.extent);
        vkCmdPushConstants(command_buffer, pipeline_layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(push), &push);
        vkCmdDraw(command_buffer, 3, 1, 0, 0);
        vkCmdEndRendering(command_buffer);
    }
    return true;
}

}  // namespace aurora::detail
