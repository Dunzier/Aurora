#include <aurora/window.hpp>

#include "window_backend.hpp"

namespace aurora {
namespace {

bool validate_desc(const WindowDesc& desc, std::string& error) {
    if (desc.size.width <= 0 || desc.size.height <= 0) {
        error = "window width and height must be positive";
        return false;
    }
    return true;
}

}  // namespace

std::unique_ptr<Window> Window::create(const WindowDesc& desc, std::string& error) {
    error.clear();
    if (!validate_desc(desc, error)) {
        return nullptr;
    }

#if defined(_WIN32)
    return detail::create_win32_window(desc, error);
#elif defined(__linux__)
    return detail::create_x11_window(desc, error);
#else
    error = "no window backend is available on this platform yet";
    return nullptr;
#endif
}

}  // namespace aurora
