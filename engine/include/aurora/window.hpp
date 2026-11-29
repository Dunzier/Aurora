#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace aurora {

// Which operating system produced a native window handle.
enum class NativeWindowKind {
    Win32,
    X11,
};

// A native window handle the host application can hand to the engine: an HWND
// on Win32 and an X11 Window on Linux. The engine interprets `value` according
// to `kind`; `connection` is the platform connection the window belongs to (an
// X11 Display*), unused on Win32. The host must keep the window and its
// connection alive until the engine is shut down.
struct NativeWindowHandle {
    NativeWindowKind kind = NativeWindowKind::Win32;
    std::uintptr_t value = 0;
    std::uintptr_t connection = 0;
};

// Client-area size in pixels.
struct WindowSize {
    int width = 0;
    int height = 0;

    friend bool operator==(const WindowSize&, const WindowSize&) = default;
};

// True when the window has no drawable client area; the platform backends
// report this as a zero size while the window is minimized.
[[nodiscard]] constexpr bool is_minimized(WindowSize size) noexcept {
    return size.width <= 0 || size.height <= 0;
}

struct WindowDesc {
    std::string title;
    WindowSize size;
    bool visible = true;
};

// An operating-system window owned by the host application. The platform
// backend is chosen at build time; application code only sees this interface.
// A Window is single-threaded: pump its events and drive its engine from the
// thread that owns the platform connection.
class Window {
public:
    using ResizeCallback = std::function<void(WindowSize)>;

    Window() = default;
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;
    virtual ~Window() = default;

    // Creates a platform window. Returns nullptr and fills `error` when the
    // window cannot be created, including on platforms without a backend.
    [[nodiscard]] static std::unique_ptr<Window> create(const WindowDesc& desc, std::string& error);

    // Drains pending OS messages and dispatches client-area size changes to
    // the resize callback. Returns false once the user has asked for the
    // window to close.
    [[nodiscard]] virtual bool pump_events() = 0;

    // Current client-area size in pixels; zero while the window is minimized.
    [[nodiscard]] virtual WindowSize size() const noexcept = 0;

    // Requests a new client-area size from the window system. The platform may
    // apply it asynchronously: the new size arrives through the resize callback
    // and size() once the window processes the change, so callers should not
    // assume it is immediate. Returns false and fills `error` when the request
    // cannot be made, including for a non-positive size.
    [[nodiscard]] virtual bool set_size(WindowSize size, std::string& error) = 0;

    // Native handle suitable for handing to the renderer.
    [[nodiscard]] virtual NativeWindowHandle native_handle() const noexcept = 0;

    // Changes the window title. Ignored once the window is closed.
    virtual void set_title(std::string title) = 0;

    // Registers the function invoked when the client area changes size,
    // including a zero size while the window is minimized.
    virtual void set_resize_callback(ResizeCallback callback) = 0;

    // Destroys the native window. Safe to call more than once.
    virtual void close() noexcept = 0;
};

}  // namespace aurora
