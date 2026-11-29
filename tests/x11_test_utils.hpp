#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <thread>

#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include "render_probes.hpp"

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

// A sampled X11 window pixel, one 8-bit channel per component.
struct X11Pixel {
    int red = 0;
    int green = 0;
    int blue = 0;
};

// Expands a masked channel to 0..255.
inline int x11_channel(unsigned long pixel, unsigned long mask) {
    if (mask == 0) {
        return 0;
    }
    unsigned int shift = 0;
    while (((mask >> shift) & 1UL) == 0UL) {
        ++shift;
    }
    const unsigned long maximum = mask >> shift;
    return static_cast<int>(((pixel & mask) >> shift) * 255UL / maximum);
}

// Captures one client-relative pixel from a mapped X11 window.
[[nodiscard]] inline bool capture_x11_pixel(Display* display, ::Window window, double x_fraction,
                                            double y_fraction, X11Pixel& pixel) {
    XWindowAttributes attributes{};
    if (XGetWindowAttributes(display, window, &attributes) == 0 || attributes.width <= 0 ||
        attributes.height <= 0) {
        return false;
    }
    XImage* image = XGetImage(display, window, 0, 0, static_cast<unsigned int>(attributes.width),
                              static_cast<unsigned int>(attributes.height), AllPlanes, ZPixmap);
    if (image == nullptr) {
        return false;
    }
    const int x = std::clamp(static_cast<int>(static_cast<double>(attributes.width) * x_fraction),
                             0, attributes.width - 1);
    const int y = std::clamp(static_cast<int>(static_cast<double>(attributes.height) * y_fraction),
                             0, attributes.height - 1);
    const unsigned long value = XGetPixel(image, x, y);
    pixel.red = x11_channel(value, image->red_mask);
    pixel.green = x11_channel(value, image->green_mask);
    pixel.blue = x11_channel(value, image->blue_mask);
    XDestroyImage(image);
    return true;
}

// Captures the whole client area into the shared probe image form used by the
// bloom and MSAA acceptance probes.
[[nodiscard]] inline bool capture_x11_image(Display* display, ::Window window,
                                            aurora::test::ProbeImage& image) {
    XWindowAttributes attributes{};
    if (XGetWindowAttributes(display, window, &attributes) == 0 || attributes.width <= 0 ||
        attributes.height <= 0) {
        return false;
    }
    XImage* source = XGetImage(display, window, 0, 0, static_cast<unsigned int>(attributes.width),
                               static_cast<unsigned int>(attributes.height), AllPlanes, ZPixmap);
    if (source == nullptr) {
        return false;
    }
    image.width = attributes.width;
    image.height = attributes.height;
    image.pixels.resize(static_cast<std::size_t>(image.width) * image.height);
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const unsigned long value = XGetPixel(source, x, y);
            image.pixels[static_cast<std::size_t>(y) * image.width + x] = aurora::test::ProbePixel{
                x11_channel(value, source->red_mask), x11_channel(value, source->green_mask),
                x11_channel(value, source->blue_mask)};
        }
    }
    XDestroyImage(source);
    return true;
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
