// A consumer that includes only Aurora's public headers must never see Vulkan
// or platform headers. The preprocessor guards below are the check; this
// translation unit exists solely to compile against the public include
// directories.
#include <aurora/engine.hpp>
#include <aurora/log.hpp>
#include <aurora/math.hpp>
#include <aurora/scene.hpp>
#include <aurora/version.hpp>
#include <aurora/window.hpp>

#if defined(VULKAN_CORE_H_) || defined(VULKAN_H_)
#error "Aurora's public headers must not include Vulkan headers"
#endif

#if defined(_X11_XLIB_H_) || defined(_WINDOWS_)
#error "Aurora's public headers must not include platform headers"
#endif
