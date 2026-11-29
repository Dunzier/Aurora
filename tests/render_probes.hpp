#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include "pixel_probe.hpp"

// Pixel-level acceptance probes shared by the Windows and X11 real-window
// tests. The platform helpers fill a ProbeImage; the measurements below turn
// two captures into the bloom-bleed and multisample-edge evidence the M5
// acceptance calls for.
namespace aurora::test {

struct ProbePixel {
    int red = 0;
    int green = 0;
    int blue = 0;
};

struct ProbeImage {
    int width = 0;
    int height = 0;
    std::vector<ProbePixel> pixels;

    [[nodiscard]] bool valid() const noexcept {
        return width > 0 && height > 0 &&
               pixels.size() == static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    }

    [[nodiscard]] ProbePixel at(int x, int y) const noexcept {
        return pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                      static_cast<std::size_t>(x)];
    }

    [[nodiscard]] ProbePixel sample(double x_fraction, double y_fraction) const noexcept {
        if (!valid()) {
            return {};
        }
        const int x = std::clamp(static_cast<int>(x_fraction * width), 0, width - 1);
        const int y = std::clamp(static_cast<int>(y_fraction * height), 0, height - 1);
        return at(x, y);
    }

    // Stable content hashes to the same value; used to wait for the compositor
    // to present a settled frame before measuring.
    [[nodiscard]] std::uint64_t fingerprint() const noexcept {
        std::uint64_t hash = 1469598103934665603ULL;
        for (const ProbePixel& pixel : pixels) {
            for (const int channel : {pixel.red, pixel.green, pixel.blue}) {
                hash ^= static_cast<std::uint64_t>(channel & 0xFF);
                hash *= 1099511628211ULL;
            }
        }
        return hash;
    }
};

// Polls `capture` until two consecutive images are identical and returns the
// settled image, or nullopt before the timeout.
template <typename Capture>
[[nodiscard]] std::optional<ProbeImage>
wait_for_settled_image(Capture&& capture,
                       std::chrono::milliseconds timeout = std::chrono::milliseconds(3000)) {
    constexpr int kStableIntervals = 2;
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    std::optional<ProbeImage> settled;
    std::uint64_t settled_fingerprint = 0;
    int stable = 0;
    while (std::chrono::steady_clock::now() < deadline) {
        if (std::optional<ProbeImage> image = capture()) {
            const std::uint64_t fingerprint = image->fingerprint();
            if (settled.has_value() && fingerprint == settled_fingerprint) {
                ++stable;
            } else {
                stable = 0;
            }
            if (stable >= kStableIntervals) {
                return settled;
            }
            settled = std::move(image);
            settled_fingerprint = fingerprint;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return std::nullopt;
}

struct BloomMeasurement {
    // Largest red increase on a pixel that was not already saturated, showing
    // the highlight bleeding into its neighbourhood.
    int max_gain = 0;
    // Largest channel-distance change and brightest red in the caller's dark
    // region after bloom. A dark region must not pick up the glow.
    int dark_change = 0;
    int dark_red = 0;
};

// Compares the same fixed view without and with bloom. `dark_*` is a
// client-fraction rectangle that must stay dark in the bloomed image.
[[nodiscard]] inline BloomMeasurement measure_bloom(const ProbeImage& flat,
                                                    const ProbeImage& bloomed, double dark_x0,
                                                    double dark_y0, double dark_x1,
                                                    double dark_y1) {
    BloomMeasurement result;
    if (!flat.valid() || !bloomed.valid() || flat.width != bloomed.width ||
        flat.height != bloomed.height) {
        return result;
    }
    for (int y = 0; y < flat.height; ++y) {
        for (int x = 0; x < flat.width; ++x) {
            const ProbePixel before = flat.at(x, y);
            if (before.red < 250) {
                result.max_gain = std::max(result.max_gain, bloomed.at(x, y).red - before.red);
            }
        }
    }
    const int left = std::clamp(static_cast<int>(dark_x0 * flat.width), 0, flat.width - 1);
    const int right = std::clamp(static_cast<int>(dark_x1 * flat.width), 0, flat.width - 1);
    const int top = std::clamp(static_cast<int>(dark_y0 * flat.height), 0, flat.height - 1);
    const int bottom = std::clamp(static_cast<int>(dark_y1 * flat.height), 0, flat.height - 1);
    for (int y = top; y <= bottom; ++y) {
        for (int x = left; x <= right; ++x) {
            const ProbePixel before = flat.at(x, y);
            const ProbePixel after = bloomed.at(x, y);
            result.dark_change = std::max(result.dark_change, pixel_distance(before, after));
            result.dark_red = std::max(result.dark_red, after.red);
        }
    }
    return result;
}

struct MsaaMeasurement {
    // The edge region's largest 1x-to-4x pixel difference and how many pixels
    // differ materially, proving the edge changed with the sample count.
    int max_edge_difference = 0;
    int differing_pixels = 0;
    // Total variation over the edge region; multisampling smooths the
    // stair-steps, so the 4x value must be lower.
    long long variation_single = 0;
    long long variation_multi = 0;
    // Points fully inside the object and the background must be unchanged.
    int interior_difference = 0;
    int background_difference = 0;
};

// Compares the same fixed view rendered at one and four samples. The region is
// given in client fractions; `interior` and `background` are points that must
// be unaffected by the sample count.
[[nodiscard]] inline MsaaMeasurement measure_msaa(const ProbeImage& single, const ProbeImage& multi,
                                                  double x0, double y0, double x1, double y1,
                                                  double interior_x, double interior_y,
                                                  double background_x, double background_y) {
    MsaaMeasurement result;
    if (!single.valid() || !multi.valid() || single.width != multi.width ||
        single.height != multi.height) {
        return result;
    }
    const int left = std::clamp(static_cast<int>(x0 * single.width), 0, single.width - 1);
    const int right = std::clamp(static_cast<int>(x1 * single.width), 0, single.width - 1);
    const int top = std::clamp(static_cast<int>(y0 * single.height), 0, single.height - 1);
    const int bottom = std::clamp(static_cast<int>(y1 * single.height), 0, single.height - 1);

    const auto total_variation = [&](const ProbeImage& image) {
        long long total = 0;
        for (int y = top; y <= bottom; ++y) {
            for (int x = left; x <= right; ++x) {
                const ProbePixel pixel = image.at(x, y);
                if (x < right) {
                    const ProbePixel next = image.at(x + 1, y);
                    total += std::abs(pixel.red - next.red) + std::abs(pixel.green - next.green) +
                             std::abs(pixel.blue - next.blue);
                }
                if (y < bottom) {
                    const ProbePixel below = image.at(x, y + 1);
                    total += std::abs(pixel.red - below.red) + std::abs(pixel.green - below.green) +
                             std::abs(pixel.blue - below.blue);
                }
            }
        }
        return total;
    };
    result.variation_single = total_variation(single);
    result.variation_multi = total_variation(multi);

    for (int y = top; y <= bottom; ++y) {
        for (int x = left; x <= right; ++x) {
            const int distance = pixel_distance(single.at(x, y), multi.at(x, y));
            result.max_edge_difference = std::max(result.max_edge_difference, distance);
            if (distance >= 12) {
                ++result.differing_pixels;
            }
        }
    }
    result.interior_difference =
        pixel_distance(single.sample(interior_x, interior_y), multi.sample(interior_x, interior_y));
    result.background_difference = pixel_distance(single.sample(background_x, background_y),
                                                  multi.sample(background_x, background_y));
    return result;
}

}  // namespace aurora::test
