#include "app.hpp"

#include <aurora/window.hpp>

#include <sstream>
#include <string>
#include <vector>

#include "harness.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

AURORA_TEST(win32_window_creates_reports_resize_and_closes) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora window test", .size = {320, 240}, .visible = false}, error);

    CHECK(window != nullptr);
    if (window == nullptr) {
        return;
    }
    CHECK_STR_EQ(error, "");
    CHECK(window->size() == (aurora::WindowSize{320, 240}));

    const aurora::NativeWindowHandle handle = window->native_handle();
    CHECK(handle.kind == aurora::NativeWindowKind::Win32);
    CHECK(handle.value != 0);

    std::vector<aurora::WindowSize> resizes;
    window->set_resize_callback([&resizes](aurora::WindowSize size) { resizes.push_back(size); });

    CHECK(window->pump_events());

    const HWND hwnd = reinterpret_cast<HWND>(handle.value);
    CHECK(SetWindowPos(hwnd, nullptr, 0, 0, 500, 400, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) !=
          0);

    RECT client{};
    CHECK(GetClientRect(hwnd, &client) != 0);
    const aurora::WindowSize expected{client.right - client.left, client.bottom - client.top};

    CHECK(window->pump_events());
    CHECK(!resizes.empty());
    CHECK(resizes.back() == expected);
    CHECK(window->size() == expected);

    CHECK(PostMessageW(hwnd, WM_CLOSE, 0, 0) != 0);
    CHECK(!window->pump_events());

    window->close();
    window->close();
}

AURORA_TEST(win32_window_rejects_invalid_utf8_title) {
    std::string error;
    const auto window =
        aurora::Window::create({.title = "\xFF", .size = {320, 240}, .visible = false}, error);

    CHECK(window == nullptr);
    CHECK(!error.empty());
}

AURORA_TEST(viewer_returns_zero_after_a_real_window_closes) {
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(
        [](std::string& error) {
            auto window = aurora::Window::create(
                {.title = "Aurora viewer test", .size = {320, 240}, .visible = false}, error);
            if (window) {
                PostMessageW(reinterpret_cast<HWND>(window->native_handle().value), WM_CLOSE, 0, 0);
            }
            return window;
        },
        [](std::string& error) { return aurora::Engine::create(error); }, logger);

    CHECK_EQ(exit_code, 0);
    CHECK(output.str().find("Vulkan device: ") != std::string::npos);
}
