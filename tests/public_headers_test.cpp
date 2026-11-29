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

#include <type_traits>

#if defined(VULKAN_CORE_H_) || defined(VULKAN_H_)
#error "Aurora's public headers must not include Vulkan headers"
#endif

#if defined(_X11_XLIB_H_) || defined(_WINDOWS_)
#error "Aurora's public headers must not include platform headers"
#endif

// The v1.0 surface keeps these source-level properties: handles are cheap
// values that may be copied and stored, and engine and window objects are
// deleted through their base class. Breaking any of these requires 2.0.
static_assert(std::is_trivially_copyable_v<aurora::SceneHandle>);
static_assert(std::is_trivially_copyable_v<aurora::NodeHandle>);
static_assert(std::is_trivially_copyable_v<aurora::MeshHandle>);
static_assert(std::is_trivially_copyable_v<aurora::EnvironmentHandle>);
static_assert(std::is_trivially_copyable_v<aurora::WindowSize>);
static_assert(std::has_virtual_destructor_v<aurora::Engine>);
static_assert(std::has_virtual_destructor_v<aurora::Window>);
