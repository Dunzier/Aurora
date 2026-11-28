#include "vulkan_swapchain.hpp"

#include "vulkan_common.hpp"

#include <algorithm>
#include <limits>

namespace aurora::detail {
namespace {

VkExtent2D choose_extent(const VkSurfaceCapabilitiesKHR& capabilities, WindowSize window_size) {
    if (capabilities.currentExtent.width != std::numeric_limits<std::uint32_t>::max()) {
        return capabilities.currentExtent;
    }
    VkExtent2D extent{};
    extent.width = std::clamp(static_cast<std::uint32_t>(window_size.width),
                              capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
    extent.height =
        std::clamp(static_cast<std::uint32_t>(window_size.height),
                   capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
    return extent;
}

bool is_srgb_format(VkFormat format) {
    switch (format) {
        case VK_FORMAT_B8G8R8A8_SRGB:
        case VK_FORMAT_R8G8B8A8_SRGB:
        case VK_FORMAT_A8B8G8R8_SRGB_PACK32:
            return true;
        default:
            return false;
    }
}

// Prefers an SRGB format with nonlinear SRGB color space; falls back to the
// first format the surface offers.
VkSurfaceFormatKHR choose_surface_format(const std::vector<VkSurfaceFormatKHR>& formats) {
    if (formats.size() == 1 && formats.front().format == VK_FORMAT_UNDEFINED) {
        // An UNDEFINED format lets the application choose, but the color space
        // must still be one the surface reported.
        return {VK_FORMAT_B8G8R8A8_SRGB, formats.front().colorSpace};
    }
    for (const VkSurfaceFormatKHR& format : formats) {
        if (format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR &&
            is_srgb_format(format.format)) {
            return format;
        }
    }
    return formats.front();
}

VkCompositeAlphaFlagBitsKHR choose_composite_alpha(VkCompositeAlphaFlagsKHR supported) {
    constexpr VkCompositeAlphaFlagBitsKHR kCandidates[] = {
        VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
    };
    for (VkCompositeAlphaFlagBitsKHR candidate : kCandidates) {
        if ((supported & candidate) != 0) {
            return candidate;
        }
    }
    return VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
}

bool has_present_mode(const std::vector<VkPresentModeKHR>& modes, VkPresentModeKHR mode) {
    return std::find(modes.begin(), modes.end(), mode) != modes.end();
}

}  // namespace

bool surface_supports_swapchain(VkPhysicalDevice physical_device, VkSurfaceKHR surface) {
    std::uint32_t format_count = 0;
    if (vkGetPhysicalDeviceSurfaceFormatsKHR(physical_device, surface, &format_count, nullptr) !=
        VK_SUCCESS) {
        return false;
    }
    std::uint32_t present_mode_count = 0;
    if (vkGetPhysicalDeviceSurfacePresentModesKHR(physical_device, surface, &present_mode_count,
                                                  nullptr) != VK_SUCCESS) {
        return false;
    }
    return format_count > 0 && present_mode_count > 0;
}

bool surface_has_drawable_area(VkPhysicalDevice physical_device, VkSurfaceKHR surface,
                               WindowSize fallback_size) {
    VkSurfaceCapabilitiesKHR capabilities{};
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_device, surface, &capabilities) !=
        VK_SUCCESS) {
        return true;
    }
    if (capabilities.currentExtent.width == std::numeric_limits<std::uint32_t>::max()) {
        return !is_minimized(fallback_size);
    }
    return capabilities.currentExtent.width > 0 && capabilities.currentExtent.height > 0;
}

bool Swapchain::create(VkPhysicalDevice physical_device, VkDevice device, VkSurfaceKHR surface,
                       WindowSize window_size, std::string& error) {
    VkSurfaceCapabilitiesKHR capabilities{};
    VkResult result =
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_device, surface, &capabilities);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkGetPhysicalDeviceSurfaceCapabilitiesKHR", result);
        return false;
    }

    std::uint32_t format_count = 0;
    result = vkGetPhysicalDeviceSurfaceFormatsKHR(physical_device, surface, &format_count, nullptr);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkGetPhysicalDeviceSurfaceFormatsKHR", result);
        return false;
    }
    std::vector<VkSurfaceFormatKHR> formats(format_count);
    result = vkGetPhysicalDeviceSurfaceFormatsKHR(physical_device, surface, &format_count,
                                                  formats.data());
    if (result != VK_SUCCESS) {
        error = vk_failure("vkGetPhysicalDeviceSurfaceFormatsKHR", result);
        return false;
    }
    if (formats.empty()) {
        error = "the window surface offers no swapchain formats";
        return false;
    }

    std::uint32_t present_mode_count = 0;
    result = vkGetPhysicalDeviceSurfacePresentModesKHR(physical_device, surface,
                                                       &present_mode_count, nullptr);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkGetPhysicalDeviceSurfacePresentModesKHR", result);
        return false;
    }
    std::vector<VkPresentModeKHR> present_modes(present_mode_count);
    result = vkGetPhysicalDeviceSurfacePresentModesKHR(physical_device, surface,
                                                       &present_mode_count, present_modes.data());
    if (result != VK_SUCCESS) {
        error = vk_failure("vkGetPhysicalDeviceSurfacePresentModesKHR", result);
        return false;
    }
    if (!has_present_mode(present_modes, VK_PRESENT_MODE_FIFO_KHR)) {
        error = "the window surface does not support FIFO presentation";
        return false;
    }

    if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) == 0) {
        error = "the window surface cannot be used as a color attachment";
        return false;
    }

    const VkSurfaceFormatKHR surface_format = choose_surface_format(formats);
    const VkExtent2D extent = choose_extent(capabilities, window_size);
    if (extent.width == 0 || extent.height == 0) {
        error = "the window has no drawable area";
        return false;
    }

    std::uint32_t image_count = capabilities.minImageCount + 1;
    if (capabilities.maxImageCount > 0 && image_count > capabilities.maxImageCount) {
        image_count = capabilities.maxImageCount;
    }

    VkSwapchainCreateInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    info.surface = surface;
    info.minImageCount = image_count;
    info.imageFormat = surface_format.format;
    info.imageColorSpace = surface_format.colorSpace;
    info.imageExtent = extent;
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.preTransform = capabilities.currentTransform;
    info.compositeAlpha = choose_composite_alpha(capabilities.supportedCompositeAlpha);
    info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    info.clipped = VK_TRUE;
    info.oldSwapchain = VK_NULL_HANDLE;

    result = vkCreateSwapchainKHR(device, &info, nullptr, &swapchain_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateSwapchainKHR", result);
        swapchain_ = VK_NULL_HANDLE;
        return false;
    }
    format_ = surface_format.format;
    extent_ = extent;

    std::uint32_t actual_image_count = 0;
    result = vkGetSwapchainImagesKHR(device, swapchain_, &actual_image_count, nullptr);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkGetSwapchainImagesKHR", result);
        destroy(device);
        return false;
    }
    images_.resize(actual_image_count);
    result = vkGetSwapchainImagesKHR(device, swapchain_, &actual_image_count, images_.data());
    if (result != VK_SUCCESS) {
        error = vk_failure("vkGetSwapchainImagesKHR", result);
        destroy(device);
        return false;
    }
    if (images_.empty()) {
        error = "the swapchain returned no images";
        destroy(device);
        return false;
    }

    image_views_.resize(images_.size(), VK_NULL_HANDLE);
    for (std::size_t index = 0; index < images_.size(); ++index) {
        VkImageViewCreateInfo view_info{};
        view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view_info.image = images_[index];
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = format_;
        view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        view_info.subresourceRange.levelCount = 1;
        view_info.subresourceRange.layerCount = 1;

        result = vkCreateImageView(device, &view_info, nullptr, &image_views_[index]);
        if (result != VK_SUCCESS) {
            error = vk_failure("vkCreateImageView", result);
            destroy(device);
            return false;
        }
    }
    return true;
}

void Swapchain::destroy(VkDevice device) noexcept {
    if (device != VK_NULL_HANDLE) {
        for (VkImageView view : image_views_) {
            if (view != VK_NULL_HANDLE) {
                vkDestroyImageView(device, view, nullptr);
            }
        }
        if (swapchain_ != VK_NULL_HANDLE) {
            vkDestroySwapchainKHR(device, swapchain_, nullptr);
        }
    }

    image_views_.clear();
    images_.clear();
    swapchain_ = VK_NULL_HANDLE;
    format_ = VK_FORMAT_UNDEFINED;
    extent_ = {};
}

}  // namespace aurora::detail
