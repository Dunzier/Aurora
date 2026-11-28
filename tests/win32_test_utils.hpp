#pragma once

#include <aurora/window.hpp>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

// Win32 helpers shared by the real-window tests.
namespace aurora::test {

// Resizes the window through SetWindowPos and returns the resulting client
// area. Returns a zero size when the resize fails.
[[nodiscard]] inline WindowSize resize_win32_window(const Window& window, int width, int height) {
    const HWND hwnd = reinterpret_cast<HWND>(window.native_handle().value);
    if (SetWindowPos(hwnd, nullptr, 0, 0, width, height,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) == 0) {
        return {};
    }
    RECT client{};
    if (GetClientRect(hwnd, &client) == 0) {
        return {};
    }
    return {client.right - client.left, client.bottom - client.top};
}

}  // namespace aurora::test
