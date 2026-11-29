#pragma once

#include <chrono>
#include <optional>
#include <thread>
#include <utility>

// Shared pixel-sampling probe for the real-window tests. Both platform capture
// pixel types expose 8-bit red, green, and blue members.
namespace aurora::test {

template <typename Pixel> [[nodiscard]] bool same_pixel(const Pixel& left, const Pixel& right) {
    return left.red == right.red && left.green == right.green && left.blue == right.blue;
}

// The sum of absolute channel differences, for "materially different" checks.
template <typename Pixel> [[nodiscard]] int pixel_distance(const Pixel& left, const Pixel& right) {
    const auto channel_distance = [](int first, int second) {
        return first > second ? first - second : second - first;
    };
    return channel_distance(left.red, right.red) + channel_distance(left.green, right.green) +
           channel_distance(left.blue, right.blue);
}

template <typename Pixel> [[nodiscard]] int pixel_level(const Pixel& pixel) {
    return pixel.red + pixel.green + pixel.blue;
}

// Polls `capture` until three consecutive values compare equal and, when
// `previous` is set, differ from it. The extra sample gives the compositor a
// full poll interval to finish presenting before the value is trusted.
// Returns the settled value, or nullopt before the timeout.
template <typename Value, typename Capture, typename Same>
[[nodiscard]] std::optional<Value>
wait_for_settled_value(Capture&& capture, std::optional<Value> previous, Same same,
                       std::chrono::milliseconds timeout = std::chrono::milliseconds(3000)) {
    constexpr int kStableIntervals = 2;
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    std::optional<Value> settled;
    int stable = 0;
    while (std::chrono::steady_clock::now() < deadline) {
        if (std::optional<Value> sample = capture()) {
            if (settled.has_value() && same(*settled, *sample)) {
                ++stable;
            } else {
                stable = 0;
            }
            if (stable >= kStableIntervals &&
                (!previous.has_value() || !same(*previous, *sample))) {
                return settled;
            }
            settled = *sample;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return std::nullopt;
}

template <typename Pixel, typename Capture>
[[nodiscard]] std::optional<Pixel>
wait_for_settled_pixel(Capture&& capture, std::optional<Pixel> previous,
                       std::chrono::milliseconds timeout = std::chrono::milliseconds(3000)) {
    return wait_for_settled_value<Pixel>(
        std::forward<Capture>(capture), previous,
        [](const Pixel& left, const Pixel& right) { return same_pixel(left, right); }, timeout);
}

}  // namespace aurora::test
