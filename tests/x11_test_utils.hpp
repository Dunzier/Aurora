#pragma once

#include <chrono>
#include <thread>

#include <X11/Xlib.h>

// Asks an X11 window to close through WM_DELETE_WINDOW, as a window manager
// does when the user clicks the close button.
inline bool send_delete_window(Display* display, ::Window window) {
    XEvent event{};
    event.xclient.type = ClientMessage;
    event.xclient.window = window;
    event.xclient.message_type = XInternAtom(display, "WM_PROTOCOLS", False);
    event.xclient.format = 32;
    event.xclient.data.l[0] = static_cast<long>(XInternAtom(display, "WM_DELETE_WINDOW", False));
    event.xclient.data.l[1] = CurrentTime;
    return XSendEvent(display, window, False, NoEventMask, &event) != 0;
}

// True once the window is mapped and viewable. Mapping goes through the window
// manager, so callers wait instead of assuming it is immediate.
inline bool wait_viewable(Display* display, ::Window window) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (std::chrono::steady_clock::now() < deadline) {
        XWindowAttributes attributes{};
        if (XGetWindowAttributes(display, window, &attributes) != 0 &&
            attributes.map_state == IsViewable) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

// Resizes the window and waits for the server to report the new client size.
// A window manager may apply the request asynchronously, on another
// connection. Returns false when the resize does not take effect.
inline bool resize_x11_window(Display* display, ::Window window, int width, int height) {
    if (XResizeWindow(display, window, static_cast<unsigned int>(width),
                      static_cast<unsigned int>(height)) == 0) {
        return false;
    }
    XSync(display, False);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (std::chrono::steady_clock::now() < deadline) {
        XWindowAttributes attributes{};
        if (XGetWindowAttributes(display, window, &attributes) != 0 && attributes.width == width &&
            attributes.height == height) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}
