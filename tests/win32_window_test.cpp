#include "app.hpp"

#include <aurora/window.hpp>

#include <filesystem>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "harness.hpp"
#include "win32_test_utils.hpp"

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
    const aurora::WindowSize expected = aurora::test::resize_win32_window(*window, 500, 400);
    CHECK(expected.width > 0);
    CHECK(expected.height > 0);

    CHECK(window->pump_events());
    CHECK(!resizes.empty());
    CHECK(resizes.back() == expected);
    CHECK(window->size() == expected);

    CHECK(PostMessageW(hwnd, WM_CLOSE, 0, 0) != 0);
    CHECK(!window->pump_events());

    window->close();
    window->close();
}

AURORA_TEST(win32_window_reports_minimize_and_restore_sizes) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora minimize test", .size = {320, 240}, .visible = false}, error);
    CHECK(window != nullptr);
    if (window == nullptr) {
        return;
    }

    std::vector<aurora::WindowSize> resizes;
    window->set_resize_callback([&resizes](aurora::WindowSize size) { resizes.push_back(size); });

    const HWND hwnd = reinterpret_cast<HWND>(window->native_handle().value);
    SendMessageW(hwnd, WM_SIZE, SIZE_MINIMIZED, 0);
    CHECK(!resizes.empty());
    if (!resizes.empty()) {
        CHECK(resizes.back() == (aurora::WindowSize{0, 0}));
    }

    SendMessageW(hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(320, 240));
    CHECK(!resizes.empty());
    if (!resizes.empty()) {
        CHECK(resizes.back() == (aurora::WindowSize{320, 240}));
    }

    window->close();
}

AURORA_TEST(win32_window_sets_its_title) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora title test", .size = {320, 240}, .visible = false}, error);
    CHECK(window != nullptr);
    if (window == nullptr) {
        return;
    }

    window->set_title("Aurora title updated");

    const HWND hwnd = reinterpret_cast<HWND>(window->native_handle().value);
    char title[128]{};
    const int length = GetWindowTextA(hwnd, title, static_cast<int>(sizeof(title)));
    CHECK(length > 0);
    CHECK_STR_EQ(title, "Aurora title updated");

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
        [](std::string& error) { return aurora::Engine::create(error); },
        (std::filesystem::path(AURORA_ASSETS_DIR) / "BoxTextured/glTF-Binary/BoxTextured.glb")
            .string(),
        std::string_view{}, aurora::viewer::SceneSettings{}, 4, false, "Aurora viewer test",
        logger);

    CHECK_EQ(exit_code, 0);
    CHECK(output.str().find("Vulkan device: ") != std::string::npos);
}
