#include <aurora/window.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace aurora::detail {
namespace {

constexpr wchar_t kWindowClassName[] = L"AuroraWindow";

std::optional<std::wstring> utf8_to_wide(std::string_view text) {
    if (text.empty()) {
        return std::wstring{};
    }
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                           static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) {
        return std::nullopt;
    }
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                        wide.data(), length);
    return wide;
}

std::string win32_error(const char* operation, DWORD error_code) {
    return std::string(operation) + " failed (Win32 error " + std::to_string(error_code) + ')';
}

std::string last_error_message(const char* operation) {
    return win32_error(operation, GetLastError());
}

class Win32Window final : public Window {
public:
    Win32Window() = default;
    Win32Window(const Win32Window&) = delete;
    Win32Window& operator=(const Win32Window&) = delete;
    ~Win32Window() override {
        close();
    }

    static std::unique_ptr<Win32Window> create(const WindowDesc& desc, std::string& error);

    bool pump_events() override;
    [[nodiscard]] WindowSize size() const noexcept override {
        return size_;
    }
    bool set_size(WindowSize size, std::string& error) override;
    [[nodiscard]] NativeWindowHandle native_handle() const noexcept override;
    void set_title(std::string title) override;
    void set_resize_callback(ResizeCallback callback) override;
    void close() noexcept override;

    LRESULT handle_message(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);

private:
    bool create_native(const WindowDesc& desc, std::string& error);
    void report_size(WindowSize size);

    HWND hwnd_ = nullptr;
    WindowSize size_{};
    bool close_requested_ = false;
    ResizeCallback resize_callback_;
};

bool ensure_window_class(std::string& error);

LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    auto* window = reinterpret_cast<Win32Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        window = static_cast<Win32Window*>(create->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
    }
    if (window != nullptr) {
        return window->handle_message(hwnd, message, wparam, lparam);
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

std::once_flag g_window_class_once;
bool g_window_class_registered = false;
DWORD g_window_class_error = 0;

bool ensure_window_class(std::string& error) {
    std::call_once(g_window_class_once, [] {
        WNDCLASSEXW window_class{};
        window_class.cbSize = sizeof(window_class);
        window_class.style = CS_HREDRAW | CS_VREDRAW;
        window_class.lpfnWndProc = &window_proc;
        window_class.hInstance = GetModuleHandleW(nullptr);
        window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        window_class.lpszClassName = kWindowClassName;

        if (RegisterClassExW(&window_class) != 0) {
            g_window_class_registered = true;
            return;
        }
        // The class registration runs once per process, so a failure here means
        // another module already owns the name. Proceeding would send our
        // messages to its window procedure, so creation must fail instead.
        g_window_class_error = GetLastError();
    });

    if (!g_window_class_registered) {
        error = win32_error("RegisterClassExW", g_window_class_error);
    }
    return g_window_class_registered;
}

std::unique_ptr<Win32Window> Win32Window::create(const WindowDesc& desc, std::string& error) {
    if (!ensure_window_class(error)) {
        return nullptr;
    }

    auto window = std::unique_ptr<Win32Window>(new Win32Window());
    if (!window->create_native(desc, error)) {
        return nullptr;
    }
    return window;
}

bool Win32Window::create_native(const WindowDesc& desc, std::string& error) {
    const std::optional<std::wstring> title = utf8_to_wide(desc.title);
    if (!title.has_value()) {
        error = "window title is not valid UTF-8";
        return false;
    }

    DWORD style = WS_OVERLAPPEDWINDOW;
    if (desc.visible) {
        style |= WS_VISIBLE;
    }

    RECT rect{0, 0, desc.size.width, desc.size.height};
    if (AdjustWindowRectEx(&rect, style, FALSE, 0) == 0) {
        error = last_error_message("AdjustWindowRectEx");
        return false;
    }

    hwnd_ = CreateWindowExW(0, kWindowClassName, title->c_str(), style, CW_USEDEFAULT,
                            CW_USEDEFAULT, static_cast<int>(rect.right - rect.left),
                            static_cast<int>(rect.bottom - rect.top), nullptr, nullptr,
                            GetModuleHandleW(nullptr), this);
    if (hwnd_ == nullptr) {
        error = last_error_message("CreateWindowExW");
        return false;
    }

    RECT client{};
    if (GetClientRect(hwnd_, &client) != 0) {
        size_ = {static_cast<int>(client.right - client.left),
                 static_cast<int>(client.bottom - client.top)};
    } else {
        size_ = desc.size;
    }
    return true;
}

bool Win32Window::pump_events() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) != 0) {
        if (message.message == WM_QUIT) {
            close_requested_ = true;
            continue;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return !close_requested_;
}

bool Win32Window::set_size(WindowSize size, std::string& error) {
    error.clear();
    if (hwnd_ == nullptr) {
        error = "the window is not open";
        return false;
    }
    if (size.width <= 0 || size.height <= 0) {
        error = "window width and height must be positive";
        return false;
    }

    // SetWindowPos takes the outer window size, so translate the requested
    // client area through the current window styles.
    RECT rect{0, 0, size.width, size.height};
    const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_STYLE));
    const DWORD ex_style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_EXSTYLE));
    if (AdjustWindowRectEx(&rect, style, FALSE, ex_style) == 0) {
        error = last_error_message("AdjustWindowRectEx");
        return false;
    }
    if (SetWindowPos(hwnd_, nullptr, 0, 0, static_cast<int>(rect.right - rect.left),
                     static_cast<int>(rect.bottom - rect.top),
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) == 0) {
        error = last_error_message("SetWindowPos");
        return false;
    }
    return true;
}

NativeWindowHandle Win32Window::native_handle() const noexcept {
    return {NativeWindowKind::Win32, reinterpret_cast<std::uintptr_t>(hwnd_)};
}

void Win32Window::set_title(std::string title) {
    if (hwnd_ == nullptr) {
        return;
    }
    const std::optional<std::wstring> wide = utf8_to_wide(title);
    if (wide.has_value()) {
        SetWindowTextW(hwnd_, wide->c_str());
    }
}

void Win32Window::set_resize_callback(ResizeCallback callback) {
    resize_callback_ = std::move(callback);
}

void Win32Window::close() noexcept {
    resize_callback_ = nullptr;
    close_requested_ = true;
    if (hwnd_ != nullptr) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

LRESULT Win32Window::handle_message(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_SIZE:
            report_size({static_cast<int>(LOWORD(lparam)), static_cast<int>(HIWORD(lparam))});
            return 0;
        case WM_CLOSE:
            close_requested_ = true;
            return 0;
        case WM_NCDESTROY:
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            break;
        default:
            break;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

void Win32Window::report_size(WindowSize size) {
    if (size == size_) {
        return;
    }
    size_ = size;
    // A minimized window reports an empty client area; hosts receive it as a
    // zero resize so they can pause rendering until the window is restored.
    if (resize_callback_) {
        resize_callback_(size_);
    }
}

}  // namespace

std::unique_ptr<Window> create_win32_window(const WindowDesc& desc, std::string& error) {
    return Win32Window::create(desc, error);
}

}  // namespace aurora::detail
