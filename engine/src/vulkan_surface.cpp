// Platform headers must precede Vulkan's platform declarations.
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#define VK_USE_PLATFORM_WIN32_KHR
#endif

#include "vulkan_surface.hpp"

#include "vulkan_common.hpp"

namespace aurora::detail {

bool create_vulkan_surface(VkInstance instance, const NativeWindowHandle& window,
                           VkSurfaceKHR& surface, std::string& error) {
    surface = VK_NULL_HANDLE;
#if defined(_WIN32)
    VkWin32SurfaceCreateInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
    info.hinstance = GetModuleHandleW(nullptr);
    info.hwnd = reinterpret_cast<HWND>(window.value);

    const VkResult result = vkCreateWin32SurfaceKHR(instance, &info, nullptr, &surface);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateWin32SurfaceKHR", result);
        return false;
    }
    return true;
#else
    // The X11 branch lands with the Linux Vulkan ticket; until then the engine
    // reports the platform gap before reaching this function.
    static_cast<void>(instance);
    static_cast<void>(window);
    error = "the X11 Vulkan surface is not implemented yet";
    return false;
#endif
}

}  // namespace aurora::detail
