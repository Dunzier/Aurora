// Acceptance driver for the Viewer on X11: finds a window by title, resizes
// it, reports the resulting client geometry, and asks it to close through
// WM_DELETE_WINDOW. Stands in for the user and window manager so CTest can
// exercise the real Viewer without a desktop.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include "x11_test_utils.hpp"

namespace {

using namespace std::chrono_literals;

constexpr int kResizeWidth = 900;
constexpr int kResizeHeight = 600;
constexpr auto kWindowTimeout = 10s;
constexpr auto kResizeTimeout = 5s;
constexpr auto kSettleTime = 300ms;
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

int channel(unsigned long pixel, unsigned long mask) {
    if (mask == 0) {
        return 0;
    }
    int shift = 0;
    while ((mask & (1UL << shift)) == 0) {
        ++shift;
    }
    const unsigned long range = mask >> shift;
    return static_cast<int>(((pixel & mask) >> shift) * 255UL / range);
}

enum class SceneKind {
    Solid,
    LitShadow,
};

struct SamplePoint {
    double x = 0.0;
    double y = 0.0;
};

struct Pixel {
    int red = 0;
    int green = 0;
    int blue = 0;
};

// Client-area red-channel thresholds, mirrored in the fixture README.
constexpr int kMinimumRed = 40;
constexpr int kDominance = 40;
constexpr int kShadowDarkness = 40;

// The acceptance scenes are generated fixtures lit by the synthesized key
// light, so a lit pixel must be red-dominant rather than one exact colour.
bool is_red_dominant(const Pixel& pixel) {
    return pixel.red >= kMinimumRed && pixel.red - pixel.green >= kDominance &&
           pixel.red - pixel.blue >= kDominance;
}

// A shadowed floor pixel is much darker than the lit floor and never
// blue-dominant, which keeps the blue clear colour from passing.
bool is_shadowed_floor(const Pixel& pixel, int lit_red) {
    return lit_red - pixel.red >= kShadowDarkness && pixel.blue <= pixel.red;
}

// Captures the client area once and samples client-relative fractions.
bool capture_pixels(Display* display, ::Window window, std::span<const SamplePoint> samples,
                    std::vector<Pixel>& pixels) {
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

    pixels.clear();
    for (const SamplePoint& sample : samples) {
        const int x = std::min(attributes.width - 1, static_cast<int>(attributes.width * sample.x));
        const int y =
            std::min(attributes.height - 1, static_cast<int>(attributes.height * sample.y));
        const unsigned long pixel = XGetPixel(image, x, y);
        pixels.push_back(Pixel{channel(pixel, image->red_mask), channel(pixel, image->green_mask),
                               channel(pixel, image->blue_mask)});
    }
    XDestroyImage(image);
    return true;
}

// Captures the samples and reports whether every one is red-dominant. `last`
// keeps the failing sample; `max_red` is the brightest red among the samples.
bool all_red_dominant(Display* display, ::Window window, std::span<const SamplePoint> samples,
                      Pixel& last, int& max_red) {
    std::vector<Pixel> pixels;
    if (!capture_pixels(display, window, samples, pixels)) {
        return false;
    }
    max_red = 0;
    for (const Pixel& pixel : pixels) {
        last = pixel;
        if (!is_red_dominant(pixel)) {
            return false;
        }
        max_red = std::max(max_red, pixel.red);
    }
    return true;
}

// The sampled client area shows the scene the driver expects. `last` carries
// the failing sample and `lit_red` the lit-floor red the shadow was compared
// against.
bool window_shows_scene(Display* display, ::Window window, SceneKind kind, Pixel& last,
                        int& lit_red) {
    if (kind == SceneKind::Solid) {
        // Sample the centre and a small cross around it.
        constexpr SamplePoint kSamples[] = {
            {0.50, 0.50}, {0.48, 0.50}, {0.52, 0.50}, {0.50, 0.48}, {0.50, 0.52}};
        return all_red_dominant(display, window, kSamples, last, lit_red);
    }

    // lit-shadow.glb places the camera on the floor's centre line: the lit
    // floor fills the lower client area and the raised occluder's shadow sits
    // above the centre. The fractions follow the fixture's authored camera.
    constexpr SamplePoint kLitSamples[] = {{0.50, 0.65}, {0.50, 0.75}, {0.50, 0.85}};
    if (!all_red_dominant(display, window, kLitSamples, last, lit_red)) {
        return false;
    }

    constexpr SamplePoint kShadowSamples[] = {
        {0.50, 0.42}, {0.48, 0.42}, {0.52, 0.42}, {0.50, 0.45}};
    std::vector<Pixel> shadow_pixels;
    if (!capture_pixels(display, window, kShadowSamples, shadow_pixels)) {
        return false;
    }
    for (const Pixel& pixel : shadow_pixels) {
        last = pixel;
        if (!is_shadowed_floor(pixel, lit_red)) {
            return false;
        }
    }
    return true;
}

bool wait_for_scene(Display* display, ::Window window, SceneKind kind) {
    Pixel last;
    int lit_red = 0;
    const auto deadline = std::chrono::steady_clock::now() + kResizeTimeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (window_shows_scene(display, window, kind, last, lit_red)) {
            return true;
        }
        std::this_thread::sleep_for(kResizePollInterval);
    }
    if (kind == SceneKind::Solid) {
        std::fprintf(stderr, "window did not show the solid scene (last sample %d,%d,%d)\n",
                     last.red, last.green, last.blue);
    } else {
        std::fprintf(stderr,
                     "window did not show the lit-shadow scene (lit red %d, last sample "
                     "%d,%d,%d)\n",
                     lit_red, last.red, last.green, last.blue);
    }
    return false;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 4) {
        std::fprintf(stderr, "usage: %s <window-title> <geometry-output> <solid|lit-shadow>\n",
                     argv[0]);
        return 2;
    }
    const std::string_view kind_name(argv[3]);
    SceneKind kind = SceneKind::Solid;
    if (kind_name == "lit-shadow") {
        kind = SceneKind::LitShadow;
    } else if (kind_name != "solid") {
        std::fprintf(stderr, "unknown scene kind '%.*s'\n", static_cast<int>(kind_name.size()),
                     kind_name.data());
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
            // Let the Viewer apply the resize and present frames at the new
            // size before sampling and asking it to close.
            std::this_thread::sleep_for(kSettleTime);
            const bool showed_scene = wait_for_scene(display, window, kind);
            if (showed_scene) {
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
    }

    XCloseDisplay(display);
    return exit_code;
}
