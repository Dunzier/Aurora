#pragma once

#include <aurora/window.hpp>

#include <string>

#include <vulkan/vulkan.h>

namespace aurora::detail {

// Creates the presentation surface for a host-owned window. `instance` must
// have been created with the platform's surface extension enabled. Platform
// headers are included by the implementation, not by this header.
[[nodiscard]] bool create_vulkan_surface(VkInstance instance, const NativeWindowHandle& window,
                                         VkSurfaceKHR& surface, std::string& error);

}  // namespace aurora::detail
