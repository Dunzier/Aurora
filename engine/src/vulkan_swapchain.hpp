#pragma once

#include <aurora/window.hpp>

#include <vulkan/vulkan.h>

#include <string>
#include <vector>

namespace aurora::detail {

// True when the surface reports at least one format and one present mode, so
// it can back a swapchain.
[[nodiscard]] bool surface_supports_swapchain(VkPhysicalDevice physical_device,
                                              VkSurfaceKHR surface);

// True when the surface has a drawable extent. `fallback_size` is used when
// the surface leaves the extent to the application. Returns true when the
// capability query fails, so a recreation attempt can report the precise error.
[[nodiscard]] bool surface_has_drawable_area(VkPhysicalDevice physical_device, VkSurfaceKHR surface,
                                             WindowSize fallback_size);

// Owns a swapchain and its image views. Callers must make the device idle
// before creating, destroying, or recreating it. Command buffers are the
// engine's per-frame resources, not the swapchain's.
class Swapchain {
public:
    Swapchain() = default;
    Swapchain(const Swapchain&) = delete;
    Swapchain& operator=(const Swapchain&) = delete;
    ~Swapchain() = default;

    // Creates the swapchain and image views. Uses FIFO presentation and an
    // SRGB surface format when one is available. The extent follows the
    // surface or, where the surface leaves it open, the supplied window size.
    [[nodiscard]] bool create(VkPhysicalDevice physical_device, VkDevice device,
                              VkSurfaceKHR surface, WindowSize window_size, std::string& error);

    // Destroys the image views and swapchain. The device must be idle. Safe
    // before create and safe to call more than once.
    void destroy(VkDevice device) noexcept;

    [[nodiscard]] VkSwapchainKHR handle() const noexcept {
        return swapchain_;
    }
    [[nodiscard]] VkExtent2D extent() const noexcept {
        return extent_;
    }
    [[nodiscard]] VkFormat format() const noexcept {
        return format_;
    }
    [[nodiscard]] const std::vector<VkImage>& images() const noexcept {
        return images_;
    }
    [[nodiscard]] const std::vector<VkImageView>& image_views() const noexcept {
        return image_views_;
    }

private:
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkFormat format_ = VK_FORMAT_UNDEFINED;
    VkExtent2D extent_{};
    std::vector<VkImage> images_;
    std::vector<VkImageView> image_views_;
};

}  // namespace aurora::detail
