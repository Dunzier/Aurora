#pragma once

#include <aurora/window.hpp>

#include <string>

#include <vulkan/vulkan.h>

namespace aurora::detail {

// The instance extension that enables surface creation on this platform, or
// nullptr where the engine has no surface backend. The matching Vulkan macros
// are only declared alongside the platform headers, which the implementation
// includes.
[[nodiscard]] const char* platform_surface_extension() noexcept;

// Owns the presentation surface for a host-owned window. The surface uses the
// platform connection carried by the native window handle; that connection
// must stay alive until the surface is destroyed.
class VulkanSurface {
public:
    VulkanSurface() = default;
    VulkanSurface(const VulkanSurface&) = delete;
    VulkanSurface& operator=(const VulkanSurface&) = delete;
    ~VulkanSurface() = default;

    // Creates the surface for `window`. `instance` must have been created with
    // platform_surface_extension() enabled.
    [[nodiscard]] bool create(VkInstance instance, const NativeWindowHandle& window,
                              std::string& error);

    // Destroys the surface. Safe before create and safe to call more than once.
    void destroy(VkInstance instance) noexcept;

    [[nodiscard]] VkSurfaceKHR handle() const noexcept {
        return surface_;
    }

private:
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
};

}  // namespace aurora::detail
