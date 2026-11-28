// Acceptance driver for the Viewer on X11: finds a window by title, resizes
// it, reports the resulting client geometry, and asks it to close through
// WM_DELETE_WINDOW. Stands in for the user and window manager so CTest can
// exercise the real Viewer without a desktop.

#include <chrono>
#include <cstdio>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>

#include <X11/Xlib.h>

#include "x11_test_utils.hpp"

namespace {

using namespace std::chrono_literals;

constexpr int kResizeWidth = 900;
constexpr int kResizeHeight = 600;
constexpr auto kWindowTimeout = 10s;
constexpr auto kResizeTimeout = 5s;
constexpr auto kPollInterval = 100ms;
constexpr auto kResizePollInterval = 50ms;

std::string fetch_name(Display* display, ::Window window) {
    char* name = nullptr;
    if (XFetchName(display, window, &name) == 0 || name == nullptr) {
        return {};
    }
    std::string result(name);
    XFree(name);
    return result;
}

::Window find_window(Display* display, ::Window parent, std::string_view title) {
    ::Window root = 0;
    ::Window parent_of_children = 0;
    ::Window* children = nullptr;
    unsigned int count = 0;
    if (XQueryTree(display, parent, &root, &parent_of_children, &children, &count) == 0) {
        return 0;
    }

    ::Window found = 0;
    for (unsigned int index = 0; index < count && found == 0; ++index) {
        // The Viewer appends the selected device to the window title, so match
        // the Aurora prefix the acceptance script already knows.
        if (fetch_name(display, children[index]).starts_with(title)) {
            found = children[index];
        }
    }
    for (unsigned int index = 0; index < count && found == 0; ++index) {
        found = find_window(display, children[index], title);
    }

    if (children != nullptr) {
        XFree(children);
    }
    return found;
}

::Window wait_for_window(Display* display, std::string_view title) {
    const auto deadline = std::chrono::steady_clock::now() + kWindowTimeout;
    const ::Window root = DefaultRootWindow(display);
    while (std::chrono::steady_clock::now() < deadline) {
        const ::Window window = find_window(display, root, title);
        if (window != 0) {
            return window;
        }
        std::this_thread::sleep_for(kPollInterval);
    }
    return 0;
}

// A window manager can apply a resize asynchronously, so wait until the
// server's geometry reflects the request rather than assuming it is immediate.
bool wait_for_size(Display* display, ::Window window, int width, int height) {
    const auto deadline = std::chrono::steady_clock::now() + kResizeTimeout;
    while (std::chrono::steady_clock::now() < deadline) {
        XWindowAttributes attributes{};
        if (XGetWindowAttributes(display, window, &attributes) != 0 && attributes.width == width &&
            attributes.height == height) {
            return true;
        }
        std::this_thread::sleep_for(kResizePollInterval);
    }
    return false;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: %s <window-title> <geometry-output>\n", argv[0]);
        return 2;
    }

    Display* display = XOpenDisplay(nullptr);
    if (display == nullptr) {
        std::fprintf(stderr, "cannot open X display\n");
        return 1;
    }

    int exit_code = 1;
    const ::Window window = wait_for_window(display, argv[1]);
    if (window == 0) {
        std::fprintf(stderr, "window titled '%s' did not appear\n", argv[1]);
    } else if (XResizeWindow(display, window, kResizeWidth, kResizeHeight) == 0) {
        std::fprintf(stderr, "XResizeWindow failed\n");
    } else {
        XSync(display, False);
        if (!wait_for_size(display, window, kResizeWidth, kResizeHeight)) {
            std::fprintf(stderr, "window did not resize to %dx%d\n", kResizeWidth, kResizeHeight);
        } else {
            std::ofstream geometry(argv[2]);
            geometry << kResizeWidth << 'x' << kResizeHeight << '\n';
            geometry.close();
            if (!geometry) {
                std::fprintf(stderr, "cannot write '%s'\n", argv[2]);
            } else if (!send_delete_window(display, window)) {
                std::fprintf(stderr, "XSendEvent(WM_DELETE_WINDOW) failed\n");
            } else {
                XSync(display, False);
                exit_code = 0;
            }
        }
    }

    XCloseDisplay(display);
    return exit_code;
}
