// Platform headers must precede Vulkan's platform declarations.
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#define VK_USE_PLATFORM_WIN32_KHR
#elif defined(__linux__)
#define VK_USE_PLATFORM_XLIB_KHR
#include <X11/Xlib.h>
#endif

#include "vulkan_surface.hpp"

#include "vulkan_common.hpp"

namespace aurora::detail {

bool ensure_vulkan_loader(std::string& error) {
#if defined(_WIN32)
    // The build delay-loads vulkan-1.dll (see CMakeLists.txt), so this probe
    // runs before the delay-load thunks would fail with an unexplained
    // exception. Naming the loader and the Win32 error keeps a missing or
    // broken deployment diagnosable.
    if (LoadLibraryW(L"vulkan-1.dll") == nullptr) {
        error = "cannot load the Vulkan loader (vulkan-1.dll), Win32 error " +
                std::to_string(GetLastError());
        return false;
    }
#else
    static_cast<void>(error);
#endif
    return true;
}

const char* platform_surface_extension() noexcept {
#if defined(_WIN32)
    return VK_KHR_WIN32_SURFACE_EXTENSION_NAME;
#elif defined(__linux__)
    return VK_KHR_XLIB_SURFACE_EXTENSION_NAME;
#else
    return nullptr;
#endif
}

bool VulkanSurface::create(VkInstance instance, const NativeWindowHandle& window,
                           std::string& error) {
    surface_ = VK_NULL_HANDLE;
#if defined(_WIN32)
    VkWin32SurfaceCreateInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
    info.hinstance = GetModuleHandleW(nullptr);
    info.hwnd = reinterpret_cast<HWND>(window.value);

    const VkResult result = vkCreateWin32SurfaceKHR(instance, &info, nullptr, &surface_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateWin32SurfaceKHR", result);
        return false;
    }
    return true;
#elif defined(__linux__)
    auto* display = reinterpret_cast<Display*>(window.connection);
    if (display == nullptr) {
        error = "the X11 window handle is missing its display connection";
        return false;
    }

    VkXlibSurfaceCreateInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR;
    info.dpy = display;
    info.window = static_cast<::Window>(window.value);

    const VkResult result = vkCreateXlibSurfaceKHR(instance, &info, nullptr, &surface_);
    if (result != VK_SUCCESS) {
        error = vk_failure("vkCreateXlibSurfaceKHR", result);
        return false;
    }
    return true;
#else
    static_cast<void>(instance);
    static_cast<void>(window);
    error = "no Vulkan surface backend is available on this platform";
    return false;
#endif
}

void VulkanSurface::destroy(VkInstance instance) noexcept {
    if (surface_ != VK_NULL_HANDLE && instance != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(instance, surface_, nullptr);
    }
    surface_ = VK_NULL_HANDLE;
}

}  // namespace aurora::detail
