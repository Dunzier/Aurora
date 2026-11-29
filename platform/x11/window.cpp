#include <aurora/window.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include <X11/Xlib.h>

namespace aurora::detail {
namespace {

std::string display_name() {
    const char* name = XDisplayName(nullptr);
    return name != nullptr ? name : "";
}

// Xlib reports asynchronous protocol errors through a process-wide handler
// that takes no user data. A trap swaps the handler for the duration of a
// request sequence and records the first error it sees, turning a would-be
// process exit into a failed creation. Window creation is single-threaded in
// M1, so the active trap is a plain static pointer.
class XErrorTrap {
public:
    XErrorTrap() : previous_(XSetErrorHandler(&handle_error)), previous_active_(active_) {
        active_ = this;
        code_ = 0;
    }
    XErrorTrap(const XErrorTrap&) = delete;
    XErrorTrap& operator=(const XErrorTrap&) = delete;
    ~XErrorTrap() {
        active_ = previous_active_;
        XSetErrorHandler(previous_);
    }

    [[nodiscard]] int error_code() const {
        return code_;
    }

private:
    static int handle_error(Display*, XErrorEvent* event) {
        if (active_ != nullptr) {
            active_->code_ = event->error_code;
        }
        return 0;
    }

    static XErrorTrap* active_;

    XErrorHandler previous_;
    XErrorTrap* previous_active_ = nullptr;
    int code_ = 0;
};

XErrorTrap* XErrorTrap::active_ = nullptr;

std::string x11_error(const char* operation, int code) {
    return std::string(operation) + " failed (X11 error " + std::to_string(code) + ')';
}

class X11Window final : public Window {
public:
    X11Window() = default;
    X11Window(const X11Window&) = delete;
    X11Window& operator=(const X11Window&) = delete;
    ~X11Window() override {
        close();
    }

    static std::unique_ptr<X11Window> create(const WindowDesc& desc, std::string& error);

    bool pump_events() override;
    [[nodiscard]] WindowSize size() const noexcept override {
        return size_;
    }
    bool set_size(WindowSize size, std::string& error) override;
    [[nodiscard]] NativeWindowHandle native_handle() const noexcept override;
    void set_title(std::string title) override;
    void set_resize_callback(ResizeCallback callback) override;
    void close() noexcept override;

private:
    bool create_native(const WindowDesc& desc, std::string& error);
    void apply_title(const std::string& title);
    void report_size(WindowSize size);
    [[nodiscard]] WindowSize current_size() const;

    Display* display_ = nullptr;
    ::Window window_ = 0;
    Atom wm_protocols_ = 0;
    Atom wm_delete_window_ = 0;
    WindowSize size_{};
    bool close_requested_ = false;
    ResizeCallback resize_callback_;
};

std::unique_ptr<X11Window> X11Window::create(const WindowDesc& desc, std::string& error) {
    auto window = std::unique_ptr<X11Window>(new X11Window());
    if (!window->create_native(desc, error)) {
        return nullptr;
    }
    return window;
}

bool X11Window::create_native(const WindowDesc& desc, std::string& error) {
    display_ = XOpenDisplay(nullptr);
    if (display_ == nullptr) {
        error = "cannot open X display '" + display_name() + '\'';
        return false;
    }

    wm_protocols_ = XInternAtom(display_, "WM_PROTOCOLS", False);
    wm_delete_window_ = XInternAtom(display_, "WM_DELETE_WINDOW", False);
    if (wm_protocols_ == 0 || wm_delete_window_ == 0) {
        error = "X server does not support WM_DELETE_WINDOW";
        return false;
    }

    const int screen = DefaultScreen(display_);
    const ::Window root = RootWindow(display_, screen);

    XSetWindowAttributes attributes{};
    attributes.event_mask = StructureNotifyMask;
    attributes.background_pixel = BlackPixel(display_, screen);

    XErrorTrap trap;
    window_ =
        XCreateWindow(display_, root, 0, 0, static_cast<unsigned int>(desc.size.width),
                      static_cast<unsigned int>(desc.size.height), 0, CopyFromParent, InputOutput,
                      DefaultVisual(display_, screen), CWEventMask | CWBackPixel, &attributes);
    XSync(display_, False);
    if (window_ == 0 || trap.error_code() != 0) {
        error = x11_error("XCreateWindow", trap.error_code());
        return false;
    }

    if (XSetWMProtocols(display_, window_, &wm_delete_window_, 1) == 0) {
        error = "XSetWMProtocols failed";
        return false;
    }

    apply_title(desc.title);

    if (desc.visible) {
        XMapWindow(display_, window_);
    }
    XSync(display_, False);
    if (trap.error_code() != 0) {
        error = x11_error("X11 window setup", trap.error_code());
        return false;
    }

    XWindowAttributes actual{};
    if (XGetWindowAttributes(display_, window_, &actual) != 0) {
        size_ = {actual.width, actual.height};
    } else {
        size_ = desc.size;
    }
    return true;
}

bool X11Window::pump_events() {
    if (display_ == nullptr) {
        return false;
    }

    while (XPending(display_) > 0) {
        XEvent event{};
        XNextEvent(display_, &event);
        switch (event.type) {
            case ConfigureNotify:
                report_size({event.xconfigure.width, event.xconfigure.height});
                break;
            case MapNotify:
                // Restoring (or first mapping) the window makes it drawable
                // again; report the size it comes back with.
                if (window_ != 0) {
                    report_size(current_size());
                }
                break;
            case UnmapNotify:
                // Window managers iconify by unmapping the window, which
                // leaves no drawable area; report the zero size a minimize
                // reports on Win32.
                report_size({0, 0});
                break;
            case ClientMessage:
                if (event.xclient.message_type == wm_protocols_ &&
                    static_cast<Atom>(event.xclient.data.l[0]) == wm_delete_window_) {
                    close_requested_ = true;
                }
                break;
            case DestroyNotify:
                window_ = 0;
                close_requested_ = true;
                break;
            default:
                break;
        }
    }
    return !close_requested_;
}

bool X11Window::set_size(WindowSize size, std::string& error) {
    error.clear();
    if (display_ == nullptr || window_ == 0) {
        error = "the window is not open";
        return false;
    }
    if (size.width <= 0 || size.height <= 0) {
        error = "window width and height must be positive";
        return false;
    }

    XErrorTrap trap;
    XResizeWindow(display_, window_, static_cast<unsigned int>(size.width),
                  static_cast<unsigned int>(size.height));
    XSync(display_, False);
    if (trap.error_code() != 0) {
        error = x11_error("XResizeWindow", trap.error_code());
        return false;
    }
    return true;
}

NativeWindowHandle X11Window::native_handle() const noexcept {
    return {NativeWindowKind::X11, static_cast<std::uintptr_t>(window_),
            reinterpret_cast<std::uintptr_t>(display_)};
}

void X11Window::set_title(std::string title) {
    if (display_ == nullptr || window_ == 0) {
        return;
    }
    apply_title(title);
    XSync(display_, False);
}

void X11Window::apply_title(const std::string& title) {
    // _NET_WM_NAME carries UTF-8 for modern window managers; WM_NAME keeps the
    // title visible to clients that predate EWMH.
    const Atom net_wm_name = XInternAtom(display_, "_NET_WM_NAME", False);
    const Atom utf8_string = XInternAtom(display_, "UTF8_STRING", False);
    XChangeProperty(display_, window_, net_wm_name, utf8_string, 8, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(title.data()),
                    static_cast<int>(title.size()));
    XStoreName(display_, window_, title.c_str());
}

void X11Window::set_resize_callback(ResizeCallback callback) {
    resize_callback_ = std::move(callback);
}

void X11Window::close() noexcept {
    resize_callback_ = nullptr;
    close_requested_ = true;
    if (display_ != nullptr) {
        XErrorTrap trap;
        if (window_ != 0) {
            XDestroyWindow(display_, window_);
            window_ = 0;
        }
        XCloseDisplay(display_);
        display_ = nullptr;
    }
}

WindowSize X11Window::current_size() const {
    XWindowAttributes attributes{};
    if (XGetWindowAttributes(display_, window_, &attributes) != 0) {
        return {attributes.width, attributes.height};
    }
    return size_;
}

void X11Window::report_size(WindowSize size) {
    if (size == size_) {
        return;
    }
    size_ = size;
    // A zero size means the window has no drawable area; report it like any
    // other resize so hosts can pause until the window is restored.
    if (resize_callback_) {
        resize_callback_(size_);
    }
}

}  // namespace

std::unique_ptr<Window> create_x11_window(const WindowDesc& desc, std::string& error) {
    return X11Window::create(desc, error);
}

}  // namespace aurora::detail
