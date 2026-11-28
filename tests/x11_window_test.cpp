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

    const Window xwindow = static_cast<Window>(handle.value);

    char* title = nullptr;
    CHECK(XFetchName(display, xwindow, &title) != 0);
    CHECK_STR_EQ(title != nullptr ? title : "", "Aurora X11 title updated");
    if (title != nullptr) {
        XFree(title);
    }

    // A window manager iconifies by unmapping the window and restores it by
    // mapping it again. The backend reports the zero size while unmapped and
    // the size the window comes back with. Mapping goes through the window
    // manager, so wait until the window is actually viewable before unmapping.
    const auto wait_viewable = [display, xwindow] {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (std::chrono::steady_clock::now() < deadline) {
            XWindowAttributes attributes{};
            if (XGetWindowAttributes(display, xwindow, &attributes) != 0 &&
                attributes.map_state == IsViewable) {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    };

    CHECK(XMapWindow(display, xwindow) != 0);
    XSync(display, False);
    CHECK(wait_viewable());
    CHECK(window->pump_events());

    CHECK(XUnmapWindow(display, xwindow) != 0);
    XSync(display, False);

    bool saw_zero = false;
    const auto zero_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!saw_zero && std::chrono::steady_clock::now() < zero_deadline) {
        if (!window->pump_events()) {
            break;
        }
        saw_zero = !resizes.empty() && resizes.back() == (aurora::WindowSize{0, 0});
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(saw_zero);

    CHECK(XMapWindow(display, xwindow) != 0);
    XSync(display, False);
    CHECK(wait_viewable());

    const aurora::WindowSize restored{320, 240};
    const auto restore_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while ((resizes.empty() || resizes.back() != restored) &&
           std::chrono::steady_clock::now() < restore_deadline) {
        if (!window->pump_events()) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(!resizes.empty());
    if (!resizes.empty()) {
        CHECK(resizes.back() == restored);
    }

    // A window manager can satisfy a resize request asynchronously, on its own
    // connection, so wait for the backend to report the requested size rather
    // than reading the server's geometry right after XSync.
    const aurora::WindowSize requested{500, 400};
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
