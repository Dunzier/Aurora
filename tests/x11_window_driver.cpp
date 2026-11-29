// Acceptance driver for the Viewer on X11: finds a window by title, resizes
// it, samples the presented scene, reports the resulting client geometry and
// samples, and asks it to close through WM_DELETE_WINDOW. Stands in for the
// user and window manager so CTest can exercise the real Viewer without a
// desktop.

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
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
    IblNone,
    IblSky,
    Showcase,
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

// Client-area thresholds, mirrored in assets/fixtures/README.md.
constexpr int kMinimumRed = 40;
constexpr int kDominance = 40;
constexpr int kShadowDarkness = 40;
constexpr int kFloorBrightnessGain = 60;
constexpr int kBlueMinimum = 160;
constexpr int kBlueDominance = 80;
constexpr int kChromeOverRough = 40;
constexpr int kClearDistance = 60;
constexpr int kSkyMinimumLevel = 60;
// The engine's linear clear colour (0.05, 0.07, 0.13) through ACES tone
// mapping, as presented in an sRGB swapchain. The bundled Showcase renders at
// exposure 0.9, which moves the reference a few levels per channel; the
// tolerance below still separates it from every sampled Skybox pixel.
constexpr Pixel kClearColour{59, 77, 117};

// The ibl.glb sample grids are measured from the fixture's authored camera and
// documented in assets/fixtures/README.md. They stay inside the sphere
// silhouettes and the floor shadow across the client aspect ratios the checks
// present.
template <std::size_t Rows, std::size_t Columns>
constexpr std::array<SamplePoint, Rows * Columns> make_grid(const double (&xs)[Columns],
                                                            const double (&ys)[Rows]) {
    std::array<SamplePoint, Rows * Columns> grid{};
    std::size_t index = 0;
    for (const double y : ys) {
        for (const double x : xs) {
            grid[index++] = SamplePoint{x, y};
        }
    }
    return grid;
}

constexpr double kChromeXs[] = {0.16, 0.175, 0.19, 0.205, 0.22, 0.235, 0.25};
constexpr double kChromeYs[] = {0.255, 0.27, 0.285, 0.30, 0.315, 0.33};
constexpr auto kChromeSamples = make_grid(kChromeXs, kChromeYs);

constexpr double kRoughXs[] = {0.44, 0.46, 0.48, 0.50, 0.52, 0.54, 0.56};
constexpr double kRoughYs[] = {0.24, 0.26, 0.28, 0.30, 0.32, 0.34};
constexpr auto kRoughSamples = make_grid(kRoughXs, kRoughYs);

constexpr double kShadowXs[] = {0.68, 0.70, 0.72, 0.74};
constexpr double kShadowYs[] = {0.54, 0.56, 0.58};
constexpr auto kShadowSamples = make_grid(kShadowXs, kShadowYs);

constexpr SamplePoint kCornerSample = {0.05, 0.05};
constexpr SamplePoint kFloorSample = {0.50, 0.82};
constexpr SamplePoint kLitShadowLitSamples[] = {{0.50, 0.65}, {0.50, 0.75}, {0.50, 0.85}};
constexpr SamplePoint kLitShadowShadowSamples[] = {
    {0.50, 0.42}, {0.48, 0.42}, {0.52, 0.42}, {0.50, 0.45}};
constexpr SamplePoint kSolidSamples[] = {
    {0.50, 0.50}, {0.48, 0.50}, {0.52, 0.50}, {0.50, 0.48}, {0.50, 0.52}};

bool is_red_dominant(const Pixel& pixel) {
    return pixel.red >= kMinimumRed && pixel.red - pixel.green >= kDominance &&
           pixel.red - pixel.blue >= kDominance;
}

// The IBL sky fixture is blue and much brighter than the engine's grey-blue
// clear colour, so both bounds together distinguish the Skybox from it.
bool is_blue_dominant(const Pixel& pixel) {
    return pixel.blue >= kBlueMinimum && pixel.blue - pixel.red >= kBlueDominance;
}

bool is_clear_colour(const Pixel& pixel) {
    return std::abs(pixel.red - kClearColour.red) + std::abs(pixel.green - kClearColour.green) +
               std::abs(pixel.blue - kClearColour.blue) <
           kClearDistance;
}

// A shadowed floor pixel is much darker than the lit floor and never
// blue-dominant, which keeps the blue clear colour from passing.
bool is_shadowed_floor(const Pixel& pixel, int lit_red) {
    return lit_red - pixel.red >= kShadowDarkness && pixel.blue <= pixel.red;
}

int pixel_level(const Pixel& pixel) {
    return pixel.red + pixel.green + pixel.blue;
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

bool capture_pixel(Display* display, ::Window window, const SamplePoint& sample, Pixel& pixel) {
    std::vector<Pixel> pixels;
    if (!capture_pixels(display, window, std::span<const SamplePoint>(&sample, 1), pixels)) {
        return false;
    }
    pixel = pixels.front();
    return true;
}

// Captures the samples and reports whether every one is red-dominant.
// `failed_index` keeps the sample that failed, `last` its pixel, and `max_red`
// the brightest red among the samples.
bool all_red_dominant(Display* display, ::Window window, std::span<const SamplePoint> samples,
                      std::size_t& failed_index, Pixel& last, int& max_red) {
    std::vector<Pixel> pixels;
    if (!capture_pixels(display, window, samples, pixels)) {
        return false;
    }
    max_red = 0;
    for (std::size_t index = 0; index < pixels.size(); ++index) {
        last = pixels[index];
        if (!is_red_dominant(last)) {
            failed_index = index;
            return false;
        }
        max_red = std::max(max_red, last.red);
    }
    return true;
}

int max_red(Display* display, ::Window window, std::span<const SamplePoint> samples) {
    std::vector<Pixel> pixels;
    if (!capture_pixels(display, window, samples, pixels)) {
        return -1;
    }
    int result = 0;
    for (const Pixel& pixel : pixels) {
        result = std::max(result, pixel.red);
    }
    return result;
}

std::string describe(const SamplePoint& sample, const Pixel& pixel) {
    std::ostringstream stream;
    stream << "sample (" << sample.x << ", " << sample.y << ") was " << pixel.red << ','
           << pixel.green << ',' << pixel.blue;
    return stream.str();
}

struct SceneCheck {
    bool ok = false;
    std::string failure;
    Pixel floor;
    Pixel corner;
};

SceneCheck check_solid(Display* display, ::Window window) {
    SceneCheck check;
    std::size_t failed_index = 0;
    Pixel last;
    int max_red_value = 0;
    check.ok = all_red_dominant(display, window, kSolidSamples, failed_index, last, max_red_value);
    if (!check.ok) {
        check.failure = "window did not show the solid scene (" +
                        describe(kSolidSamples[failed_index], last) + ')';
    }
    return check;
}

// lit-shadow.glb places the camera on the floor's centre line: the lit floor
// fills the lower client area and the raised occluder's shadow sits above the
// centre. The fractions follow the fixture's authored camera.
SceneCheck check_lit_shadow(Display* display, ::Window window) {
    SceneCheck check;
    std::size_t failed_index = 0;
    Pixel last;
    int lit_red = 0;
    if (!all_red_dominant(display, window, kLitShadowLitSamples, failed_index, last, lit_red)) {
        check.failure = "window did not show the lit floor (" +
                        describe(kLitShadowLitSamples[failed_index], last) + ')';
        return check;
    }

    std::vector<Pixel> shadow_pixels;
    if (!capture_pixels(display, window, kLitShadowShadowSamples, shadow_pixels)) {
        check.failure = "cannot capture the lit-shadow shadow samples";
        return check;
    }
    for (std::size_t index = 0; index < shadow_pixels.size(); ++index) {
        const Pixel& pixel = shadow_pixels[index];
        if (!is_shadowed_floor(pixel, lit_red)) {
            check.failure = "window did not show the shadowed floor (lit red " +
                            std::to_string(lit_red) + ", " +
                            describe(kLitShadowShadowSamples[index], pixel) + ')';
            return check;
        }
    }
    check.ok = true;
    return check;
}

// ibl.glb shows the same scene with and without the ibl-sky.hdr Environment.
// The corner shows the Skybox only when an Environment is attached; the floor
// gains indirect light, the red dielectric sphere's shadow stays darker than
// the lit floor, and the chrome sphere's sun reflection outshines the rough
// metal's blurred one. The sky run compares its floor against the direct-light
// run's floor.
SceneCheck check_ibl(Display* display, ::Window window, bool with_environment,
                     const Pixel* reference_floor) {
    SceneCheck check;
    if (!capture_pixel(display, window, kCornerSample, check.corner)) {
        check.failure = "cannot capture the skybox corner";
        return check;
    }
    const bool corner_blue = is_blue_dominant(check.corner);
    if (with_environment && !corner_blue) {
        check.failure = "the skybox corner " + describe(kCornerSample, check.corner) +
                        "; expected a blue-dominant Skybox corner with the Environment";
        return check;
    }
    if (!with_environment && corner_blue) {
        check.failure = "the skybox corner " + describe(kCornerSample, check.corner) +
                        "; expected the clear colour, not a Skybox, without an Environment";
        return check;
    }

    if (!capture_pixel(display, window, kFloorSample, check.floor)) {
        check.failure = "cannot capture the floor sample";
        return check;
    }
    if (with_environment) {
        if (reference_floor == nullptr) {
            check.failure = "the Environment run has no direct-light floor sample to compare with";
            return check;
        }
        if (pixel_level(check.floor) - pixel_level(*reference_floor) < kFloorBrightnessGain) {
            check.failure = "the floor " + describe(kFloorSample, check.floor) +
                            "; expected it to be significantly brighter than the direct-light " +
                            "floor (" + std::to_string(reference_floor->red) + ',' +
                            std::to_string(reference_floor->green) + ',' +
                            std::to_string(reference_floor->blue) + ')';
            return check;
        }
    }

    std::vector<Pixel> shadow_pixels;
    if (!capture_pixels(display, window, kShadowSamples, shadow_pixels)) {
        check.failure = "cannot capture the shadow samples";
        return check;
    }
    for (std::size_t index = 0; index < shadow_pixels.size(); ++index) {
        const Pixel& pixel = shadow_pixels[index];
        if (check.floor.red - pixel.red < kShadowDarkness) {
            check.failure = "the shadowed floor " + describe(kShadowSamples[index], pixel) +
                            "; expected it to be significantly darker than the lit floor (red " +
                            std::to_string(check.floor.red) + ')';
            return check;
        }
    }

    const int chrome_red = max_red(display, window, kChromeSamples);
    const int rough_red = max_red(display, window, kRoughSamples);
    if (chrome_red < 0 || rough_red < 0) {
        check.failure = "cannot capture the sphere samples";
        return check;
    }
    if (chrome_red - rough_red < kChromeOverRough) {
        check.failure = "the chrome sphere's brightest sample (red " + std::to_string(chrome_red) +
                        ") did not materially exceed the rough metal's (red " +
                        std::to_string(rough_red) + ')';
        return check;
    }

    check.ok = true;
    return check;
}

SceneCheck check_showcase(Display* display, ::Window window) {
    SceneCheck check;
    if (!capture_pixel(display, window, kCornerSample, check.corner)) {
        check.failure = "cannot capture the showcase corner";
        return check;
    }
    // A lit Skybox pixel is bright; the level bound rejects an unpainted or
    // black window while the distance bound rejects the clear colour.
    if (pixel_level(check.corner) < kSkyMinimumLevel) {
        check.failure = "the showcase corner " + describe(kCornerSample, check.corner) +
                        "; expected a lit Skybox pixel";
        return check;
    }
    if (is_clear_colour(check.corner)) {
        check.failure = "the showcase corner " + describe(kCornerSample, check.corner) +
                        "; expected the Skybox rather than the clear colour";
        return check;
    }
    check.ok = true;
    return check;
}

SceneCheck wait_for_scene(Display* display, ::Window window, SceneKind kind,
                          const Pixel* reference_floor) {
    const auto deadline = std::chrono::steady_clock::now() + kResizeTimeout;
    SceneCheck last_check;
    while (std::chrono::steady_clock::now() < deadline) {
        switch (kind) {
            case SceneKind::Solid:
                last_check = check_solid(display, window);
                break;
            case SceneKind::LitShadow:
                last_check = check_lit_shadow(display, window);
                break;
            case SceneKind::IblNone:
                last_check = check_ibl(display, window, false, nullptr);
                break;
            case SceneKind::IblSky:
                last_check = check_ibl(display, window, true, reference_floor);
                break;
            case SceneKind::Showcase:
                last_check = check_showcase(display, window);
                break;
        }
        if (last_check.ok) {
            return last_check;
        }
        std::this_thread::sleep_for(kResizePollInterval);
    }
    return last_check;
}

bool write_floor_sample(const char* path, const Pixel& floor) {
    std::ofstream samples(path);
    if (!samples) {
        return false;
    }
    samples << "floor " << floor.red << ' ' << floor.green << ' ' << floor.blue << '\n';
    return static_cast<bool>(samples);
}

bool read_floor_sample(const char* path, Pixel& floor) {
    std::ifstream samples(path);
    if (!samples) {
        return false;
    }
    std::string key;
    while (samples >> key) {
        int red = 0;
        int green = 0;
        int blue = 0;
        if (key == "floor" && samples >> red >> green >> blue) {
            floor = Pixel{red, green, blue};
            return true;
        }
        std::string rest;
        std::getline(samples, rest);
    }
    return false;
}

bool parse_scene_kind(std::string_view name, SceneKind& kind) {
    if (name == "solid") {
        kind = SceneKind::Solid;
    } else if (name == "lit-shadow") {
        kind = SceneKind::LitShadow;
    } else if (name == "ibl-none") {
        kind = SceneKind::IblNone;
    } else if (name == "ibl-sky") {
        kind = SceneKind::IblSky;
    } else if (name == "showcase") {
        kind = SceneKind::Showcase;
    } else {
        return false;
    }
    return true;
}

bool needs_samples(SceneKind kind) {
    return kind == SceneKind::IblNone || kind == SceneKind::IblSky;
}

}  // namespace

int main(int argc, char** argv) {
    constexpr std::string_view kUsage =
        "usage: %s <window-title> <geometry-output> "
        "<solid|lit-shadow|ibl-none|ibl-sky|showcase> [<samples-output>] "
        "[<reference-samples>]\n";
    if (argc < 4) {
        std::fprintf(stderr, kUsage.data(), argv[0]);
        return 2;
    }
    SceneKind kind = SceneKind::Solid;
    if (!parse_scene_kind(argv[3], kind)) {
        std::fprintf(stderr, "unknown scene kind '%s'\n", argv[3]);
        return 2;
    }
    // The IBL kinds record their floor and corner samples; the sky run also
    // reads the direct-light run's samples as its reference.
    const int expected_argc = kind == SceneKind::IblNone ? 5 : kind == SceneKind::IblSky ? 6 : 4;
    if (argc != expected_argc) {
        std::fprintf(stderr, kUsage.data(), argv[0]);
        return 2;
    }
    const char* samples_output = needs_samples(kind) ? argv[4] : nullptr;
    Pixel reference_floor;
    const Pixel* reference = nullptr;
    if (kind == SceneKind::IblSky) {
        if (!read_floor_sample(argv[5], reference_floor)) {
            std::fprintf(stderr, "cannot read the direct-light floor sample from '%s'\n", argv[5]);
            return 2;
        }
        reference = &reference_floor;
    }

    Display* display = XOpenDisplay(nullptr);
    if (display == nullptr) {
        std::fprintf(stderr, "cannot open X display\n");
        return 1;
    }

    // The Viewer creates its window with the version-only title and appends
    // the selected device after loading the Scene and Environment, so wait for
    // the device suffix rather than the initial title.
    int exit_code = 1;
    const std::string title_prefix = std::string(argv[1]) + " - ";
    const ::Window window = wait_for_window(display, title_prefix);
    if (window == 0) {
        std::fprintf(stderr, "window titled '%s<device>' did not appear\n", title_prefix.c_str());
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
            const SceneCheck check = wait_for_scene(display, window, kind, reference);
            if (!check.ok) {
                std::fprintf(stderr, "%s\n", check.failure.c_str());
            } else {
                std::ofstream geometry(argv[2]);
                geometry << kResizeWidth << 'x' << kResizeHeight << '\n';
                // The final title carries the selected device; the acceptance
                // script compares it with the Viewer's device log line.
                geometry << "title " << fetch_name(display, window) << '\n';
                geometry.close();
                if (!geometry) {
                    std::fprintf(stderr, "cannot write '%s'\n", argv[2]);
                } else if (samples_output != nullptr &&
                           !write_floor_sample(samples_output, check.floor)) {
                    std::fprintf(stderr, "cannot write '%s'\n", samples_output);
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
