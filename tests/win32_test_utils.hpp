#pragma once

#include <aurora/window.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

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

// A visible window's captured content, with the client area's offset inside
// the frame. Pixels are top-down 0xAARRGGBB samples.
struct WindowCapture {
    int width = 0;
    int height = 0;
    int client_x = 0;
    int client_y = 0;
    int client_width = 0;
    int client_height = 0;
    std::vector<std::uint32_t> pixels;

    struct Sample {
        int red = 0;
        int green = 0;
        int blue = 0;
    };

    // Samples the pixel at a client-relative fraction of the window.
    [[nodiscard]] Sample sample(double x_fraction, double y_fraction) const noexcept {
        Sample result;
        if (pixels.empty() || width <= 0 || height <= 0) {
            return result;
        }
        const int x = client_x + static_cast<int>(static_cast<double>(client_width) * x_fraction);
        const int y = client_y + static_cast<int>(static_cast<double>(client_height) * y_fraction);
        if (x < 0 || x >= width || y < 0 || y >= height) {
            return result;
        }
        const std::uint32_t pixel = pixels[static_cast<std::size_t>(y) * width + x];
        result.red = static_cast<int>((pixel >> 16U) & 0xFFU);
        result.green = static_cast<int>((pixel >> 8U) & 0xFFU);
        result.blue = static_cast<int>(pixel & 0xFFU);
        return result;
    }

    // The sums of the 8-bit channels over the client area, for "materially
    // brighter" checks that compare whole presented images.
    [[nodiscard]] long long red_sum() const noexcept {
        return channel_sum(16U);
    }
    [[nodiscard]] long long green_sum() const noexcept {
        return channel_sum(8U);
    }
    [[nodiscard]] long long blue_sum() const noexcept {
        return channel_sum(0U);
    }

private:
    [[nodiscard]] long long channel_sum(unsigned shift) const noexcept {
        long long sum = 0;
        for (int y = 0; y < client_height; ++y) {
            for (int x = 0; x < client_width; ++x) {
                const auto index =
                    static_cast<std::size_t>(client_y + y) * static_cast<std::size_t>(width) +
                    static_cast<std::size_t>(client_x + x);
                if (index < pixels.size()) {
                    sum += (pixels[index] >> shift) & 0xFFU;
                }
            }
        }
        return sum;
    }
};

// Captures a visible window through PrintWindow, which renders the
// DWM-composited content including a Vulkan swapchain image. Returns false
// when the window has no size or the capture fails.
[[nodiscard]] inline bool capture_win32_window(const Window& window, WindowCapture& capture) {
    const HWND hwnd = reinterpret_cast<HWND>(window.native_handle().value);
    RECT window_rect{};
    RECT client_rect{};
    if (GetWindowRect(hwnd, &window_rect) == 0 || GetClientRect(hwnd, &client_rect) == 0) {
        return false;
    }
    capture.width = window_rect.right - window_rect.left;
    capture.height = window_rect.bottom - window_rect.top;
    capture.client_width = client_rect.right - client_rect.left;
    capture.client_height = client_rect.bottom - client_rect.top;
    if (capture.width <= 0 || capture.height <= 0 || capture.client_width <= 0 ||
        capture.client_height <= 0) {
        return false;
    }
    POINT client_origin{0, 0};
    if (ClientToScreen(hwnd, &client_origin) == 0) {
        return false;
    }
    capture.client_x = client_origin.x - window_rect.left;
    capture.client_y = client_origin.y - window_rect.top;

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = capture.width;
    info.bmiHeader.biHeight = -capture.height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    if (screen == nullptr) {
        return false;
    }
    HDC memory = CreateCompatibleDC(screen);
    ReleaseDC(nullptr, screen);
    if (memory == nullptr) {
        return false;
    }
    HBITMAP bitmap = CreateDIBSection(memory, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bitmap == nullptr || bits == nullptr) {
        DeleteDC(memory);
        if (bitmap != nullptr) {
            DeleteObject(bitmap);
        }
        return false;
    }
    HGDIOBJ previous = SelectObject(memory, bitmap);
    // PW_RENDERFULLCONTENT makes the window render its full content, which is
    // what exposes GPU-composited swapchain images to PrintWindow.
    constexpr UINT kRenderFullContent = 0x00000002;
    const BOOL printed = PrintWindow(hwnd, memory, kRenderFullContent);
    SelectObject(memory, previous);
    DeleteDC(memory);
    if (printed == 0) {
        DeleteObject(bitmap);
        return false;
    }
    const auto* pixels = static_cast<const std::uint32_t*>(bits);
    capture.pixels.assign(pixels,
                          pixels + static_cast<std::size_t>(capture.width) * capture.height);
    DeleteObject(bitmap);
    return true;
}

}  // namespace aurora::test
