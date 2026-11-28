#pragma once

#include <aurora/window.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace aurora {

// Outcome of an engine lifecycle call. Operational failures are reported as
// statuses with a descriptive error string rather than signalled as exceptions.
enum class EngineStatus {
    Ok,
    InvalidArgument,
    NotInitialized,
    AlreadyInitialized,
    UnsupportedPlatform,
    VulkanError,
};

[[nodiscard]] std::string_view to_string(EngineStatus status) noexcept;

// The kind of Vulkan physical device the engine selected.
enum class DeviceType {
    Other,
    IntegratedGpu,
    DiscreteGpu,
    VirtualGpu,
    Cpu,
};

[[nodiscard]] std::string_view to_string(DeviceType type) noexcept;

// The Vulkan physical device selected during initialization. The name and
// type are reported so hosts can log or display the active device.
struct DeviceInfo {
    std::string name;
    DeviceType type = DeviceType::Other;
    std::uint32_t vendor_id = 0;
    std::uint32_t device_id = 0;
};

// Everything the engine needs to initialize: the host-owned window to render
// into and its current client-area size. The window and its platform
// connection must stay valid until shutdown.
struct EngineDesc {
    NativeWindowHandle window;
    WindowSize size;
};

// The Aurora engine. Hosts own the Window; the engine creates the Vulkan
// objects that render into it.
//
// The lifecycle is create -> initialize -> (render_frame | resize)* ->
// shutdown. initialize, render_frame, and resize return a status and fill
// `error` with a human-readable message on failure. shutdown is idempotent, so
// hosts may call it after a failed initialize and more than once on the normal
// path. After shutdown the engine may be initialized again, which creates
// fresh Vulkan objects for the same or a different window.
//
// The engine is single-threaded: call its functions from the thread that owns
// the window's platform connection.
//
// Vulkan types never appear in this interface.
class Engine {
public:
    Engine() = default;
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;
    virtual ~Engine() = default;

    // Creates an uninitialized engine. Returns nullptr and fills `error` when
    // no engine backend exists on this platform.
    [[nodiscard]] static std::unique_ptr<Engine> create(std::string& error);

    // Creates the Vulkan instance, surface, device, and graphics/present
    // queue. On failure the engine releases anything it created and remains
    // uninitialized.
    [[nodiscard]] virtual EngineStatus initialize(const EngineDesc& desc, std::string& error) = 0;

    // Renders one frame: acquires a swapchain image, clears it, and presents
    // it. FIFO presentation paces the loop. Out-of-date and suboptimal results
    // are handled by recreating the swapchain. While the window is minimized
    // this does nothing and returns Ok.
    [[nodiscard]] virtual EngineStatus render_frame(std::string& error) = 0;

    // Tells the engine that the window's client area changed size. A zero size
    // means the window is minimized: the engine pauses rendering until a
    // non-zero size arrives, then recreates the swapchain before the next
    // frame. A negative dimension is invalid and returns InvalidArgument.
    [[nodiscard]] virtual EngineStatus resize(WindowSize size, std::string& error) = 0;

    // Releases every Vulkan object. Safe before initialize and safe to call
    // more than once.
    virtual void shutdown() noexcept = 0;

    // The device selected by initialize; empty until initialization succeeds.
    [[nodiscard]] virtual const DeviceInfo& device() const noexcept = 0;
};

}  // namespace aurora
