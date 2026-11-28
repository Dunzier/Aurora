#include <aurora/window.hpp>

#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include <X11/Xlib.h>

#include "harness.hpp"
#include "x11_test_utils.hpp"

AURORA_TEST(x11_window_creates_reports_resize_and_closes) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora X11 window test", .size = {320, 240}, .visible = false}, error);

    CHECK(window != nullptr);
    if (window == nullptr) {
        return;
    }
    CHECK_STR_EQ(error, "");
    CHECK(window->size() == (aurora::WindowSize{320, 240}));

    const aurora::NativeWindowHandle handle = window->native_handle();
    CHECK(handle.kind == aurora::NativeWindowKind::X11);
    CHECK(handle.value != 0);

    std::vector<aurora::WindowSize> resizes;
    window->set_resize_callback([&resizes](aurora::WindowSize size) { resizes.push_back(size); });

    CHECK(window->pump_events());

    window->set_title("Aurora X11 title updated");

    Display* display = XOpenDisplay(nullptr);
    CHECK(display != nullptr);
    if (display == nullptr) {
        window->close();
        return;
    }

    char* title = nullptr;
    CHECK(XFetchName(display, static_cast<Window>(handle.value), &title) != 0);
    CHECK_STR_EQ(title != nullptr ? title : "", "Aurora X11 title updated");
    if (title != nullptr) {
        XFree(title);
    }

    // A window manager can satisfy a resize request asynchronously, on its own
    // connection, so wait for the backend to report the requested size rather
    // than reading the server's geometry right after XSync.
    const aurora::WindowSize requested{500, 400};
    const Window xwindow = static_cast<Window>(handle.value);
    CHECK(XResizeWindow(display, xwindow, requested.width, requested.height) != 0);
    XSync(display, False);

    const auto resize_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while ((resizes.empty() || resizes.back() != requested) &&
           std::chrono::steady_clock::now() < resize_deadline) {
        if (!window->pump_events()) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    CHECK(!resizes.empty());
    if (!resizes.empty()) {
        CHECK(resizes.back() == requested);
    }
    CHECK(window->size() == requested);

    CHECK(send_delete_window(display, xwindow));
    XSync(display, False);
    XCloseDisplay(display);

    bool running = true;
    const auto close_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (running && std::chrono::steady_clock::now() < close_deadline) {
        running = window->pump_events();
        if (running) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    CHECK(!running);

    window->close();
    window->close();
}
