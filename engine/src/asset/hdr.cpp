#include "image.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aurora::asset {
namespace {

constexpr std::string_view kRadianceMagic = "#?RADIANCE";
constexpr std::string_view kRgbeMagic = "#?RGBE";
constexpr std::string_view kRgbeFormat = "32-bit_rle_rgbe";
constexpr std::string_view kXyzeFormat = "32-bit_rle_xyze";

void trim(std::string_view& line) noexcept {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
        line.remove_suffix(1);
    }
}

// Reads one newline-terminated line and advances `position` past it. Header
// lines must end with a newline, so a line at end of input is truncated.
bool read_line(std::span<const std::uint8_t> bytes, std::size_t& position,
               std::string_view& line) noexcept {
    if (position >= bytes.size()) {
        return false;
    }
    const auto* start = bytes.data() + position;
    const void* newline = std::memchr(start, '\n', bytes.size() - position);
    if (newline == nullptr) {
        return false;
    }
    const std::size_t length = static_cast<const std::uint8_t*>(newline) - start;
    line = std::string_view(reinterpret_cast<const char*>(start), length);
    position += length + 1;
    trim(line);
    return true;
}

bool read_bytes(std::span<const std::uint8_t> bytes, std::size_t& position, std::uint8_t* output,
                std::size_t count) noexcept {
    if (count > bytes.size() - position) {
        return false;
    }
    if (count != 0) {
        std::memcpy(output, bytes.data() + position, count);
    }
    position += count;
    return true;
}

bool parse_float(std::string_view text, float& value) noexcept {
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size();
}

bool parse_dimension(std::string_view text, std::uint32_t& value) noexcept {
    if (text.empty()) {
        return false;
    }
    std::uint64_t parsed = 0;
    for (const char character : text) {
        if (character < '0' || character > '9') {
            return false;
        }
        parsed = parsed * 10U + static_cast<std::uint64_t>(character - '0');
        if (parsed > std::numeric_limits<std::uint32_t>::max()) {
            return false;
        }
    }
    value = static_cast<std::uint32_t>(parsed);
    return true;
}

struct Header {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    float exposure = 1.0F;
};

bool parse_resolution(std::string_view line, Header& header, std::string& error) {
    std::array<std::string_view, 4> tokens{};
    std::size_t count = 0;
    std::size_t index = 0;
    while (index < line.size()) {
        while (index < line.size() && (line[index] == ' ' || line[index] == '\t')) {
            ++index;
        }
        if (index >= line.size()) {
            break;
        }
        const std::size_t start = index;
        while (index < line.size() && line[index] != ' ' && line[index] != '\t') {
            ++index;
        }
        if (count == tokens.size()) {
            error = "HDR: malformed resolution line";
            return false;
        }
        tokens[count++] = line.substr(start, index - start);
    }
    if (count != tokens.size()) {
        error = "HDR: the resolution line must be '-Y <height> +X <width>'";
        return false;
    }
    if (tokens[0] != "-Y" || tokens[2] != "+X") {
        error = "HDR: unsupported resolution orientation; only '-Y <height> +X <width>' is "
                "supported";
        return false;
    }
    if (!parse_dimension(tokens[1], header.height) || !parse_dimension(tokens[3], header.width)) {
        error = "HDR: the resolution line has invalid dimensions";
        return false;
    }
    if (header.width == 0 || header.height == 0) {
        error = "HDR: image dimensions must be positive";
        return false;
    }
    const std::uint64_t pixels =
        static_cast<std::uint64_t>(header.width) * static_cast<std::uint64_t>(header.height);
    if (pixels > kMaxHdrPixels) {
        error = "HDR: image exceeds the 16-million-pixel HDR limit";
        return false;
    }
    return true;
}

bool parse_header(std::span<const std::uint8_t> bytes, std::size_t& position, Header& header,
                  std::string& error) {
    std::string_view line;
    if (!read_line(bytes, position, line)) {
        error = "HDR: the file is too short to hold a header";
        return false;
    }
    if (line != kRadianceMagic && line != kRgbeMagic) {
        error = "HDR: missing the #?RADIANCE or #?RGBE magic line";
        return false;
    }

    bool have_format = false;
    while (true) {
        if (!read_line(bytes, position, line)) {
            error = "HDR: truncated header (missing the blank line before the resolution)";
            return false;
        }
        if (line.empty()) {
            break;
        }
        if (line.front() == '#') {
            continue;
        }
        const std::size_t equals = line.find('=');
        if (equals == std::string_view::npos) {
            error = "HDR: malformed header line";
            return false;
        }
        const std::string_view name = line.substr(0, equals);
        const std::string_view value = line.substr(equals + 1);
        if (name == "FORMAT") {
            if (value == kXyzeFormat) {
                error = "HDR: XYZE-encoded images are not supported";
                return false;
            }
            if (value != kRgbeFormat) {
                error = "HDR: unsupported FORMAT '" + std::string(value) +
                        "', expected 32-bit_rle_rgbe";
                return false;
            }
            have_format = true;
        } else if (name == "EXPOSURE") {
            float exposure = 0.0F;
            if (!parse_float(value, exposure) || !std::isfinite(exposure) || exposure <= 0.0F) {
                error = "HDR: EXPOSURE must be a finite value greater than zero";
                return false;
            }
            header.exposure = exposure;
        }
        // COLORCORR and every other variable are informational here: the
        // scanline data is already linear RGBE.
    }
    if (!have_format) {
        error = "HDR: missing FORMAT=32-bit_rle_rgbe";
        return false;
    }
    if (!read_line(bytes, position, line)) {
        error = "HDR: truncated file (missing the resolution line)";
        return false;
    }
    return parse_resolution(line, header, error);
}

// RGBE stores a shared exponent over 8-bit mantissas. A zero exponent encodes
// black; otherwise each channel is (byte + 0.5) * 2^(exponent - 136). EXPOSURE
// records the scale a writer applied, so dividing recovers scene radiance.
float rgbe_to_float(std::uint8_t channel, std::uint8_t exponent, float exposure) noexcept {
    if (exponent == 0) {
        return 0.0F;
    }
    const float scale = std::ldexp(1.0F, static_cast<int>(exponent) - 136);
    return (static_cast<float>(channel) + 0.5F) * scale / exposure;
}

void store_pixel(const std::uint8_t* rgbe, float exposure, float* output) noexcept {
    output[0] = rgbe_to_float(rgbe[0], rgbe[3], exposure);
    output[1] = rgbe_to_float(rgbe[1], rgbe[3], exposure);
    output[2] = rgbe_to_float(rgbe[2], rgbe[3], exposure);
}

// Decodes one scanline into `channels` (four bytes per pixel). `first` holds
// the scanline's first four bytes, which the caller has already consumed.
bool decode_scanline(std::span<const std::uint8_t> bytes, std::size_t& position,
                     std::uint32_t width, const std::uint8_t* first, float exposure,
                     std::uint8_t* channels, float* output, std::string& error) {
    const bool new_style_rle = width >= 8 && width <= 32767 && first[0] == 2 && first[1] == 2;
    if (new_style_rle) {
        const std::uint32_t encoded_width =
            (static_cast<std::uint32_t>(first[2]) << 8U) | static_cast<std::uint32_t>(first[3]);
        if (encoded_width != width) {
            error = "HDR: RLE scanline length does not match the image width";
            return false;
        }
        for (std::size_t plane = 0; plane < 4; ++plane) {
            std::size_t decoded = 0;
            while (decoded < width) {
                std::uint8_t count = 0;
                if (!read_bytes(bytes, position, &count, 1)) {
                    error = "HDR: truncated RLE scanline";
                    return false;
                }
                if (count == 0) {
                    error = "HDR: RLE run has zero length";
                    return false;
                }
                if (count > 128) {
                    const std::size_t repeat = static_cast<std::size_t>(count) - 128;
                    if (decoded + repeat > width) {
                        error = "HDR: RLE run exceeds the scanline width";
                        return false;
                    }
                    std::uint8_t value = 0;
                    if (!read_bytes(bytes, position, &value, 1)) {
                        error = "HDR: truncated RLE run";
                        return false;
                    }
                    for (std::size_t index = 0; index < repeat; ++index) {
                        channels[(decoded + index) * 4 + plane] = value;
                    }
                    decoded += repeat;
                } else {
                    const std::size_t literal = count;
                    if (decoded + literal > width) {
                        error = "HDR: literal run exceeds the scanline width";
                        return false;
                    }
                    for (std::size_t index = 0; index < literal; ++index) {
                        if (!read_bytes(bytes, position, &channels[(decoded + index) * 4 + plane],
                                        1)) {
                            error = "HDR: truncated RLE scanline";
                            return false;
                        }
                    }
                    decoded += literal;
                }
            }
        }
    } else {
        std::memcpy(channels, first, 4);
        const std::size_t remaining = (static_cast<std::size_t>(width) - 1) * 4;
        if (!read_bytes(bytes, position, channels + 4, remaining)) {
            error = "HDR: truncated scanline";
            return false;
        }
        // Old-style RLE marks a repeated pixel with an RGBE triple of (1,1,1)
        // and the repeat count in the exponent, anywhere a pixel may appear.
        // Such a triple is indistinguishable from a legitimate flat pixel, so
        // every flat scanline pixel is checked instead of silently misreading
        // the run.
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::uint8_t* rgbe = channels + static_cast<std::size_t>(x) * 4;
            if (rgbe[0] == 1 && rgbe[1] == 1 && rgbe[2] == 1) {
                error = "HDR: old-style RLE scanlines are not supported";
                return false;
            }
        }
    }

    for (std::uint32_t x = 0; x < width; ++x) {
        store_pixel(channels + static_cast<std::size_t>(x) * 4, exposure,
                    output + static_cast<std::size_t>(x) * 3);
    }
    return true;
}

}  // namespace

bool decode_hdr(std::span<const std::uint8_t> bytes, FloatImage& image, std::string& error) {
    error.clear();
    image = FloatImage{};

    Header header;
    std::size_t position = 0;
    if (!parse_header(bytes, position, header, error)) {
        return false;
    }

    FloatImage decoded;
    decoded.width = header.width;
    decoded.height = header.height;
    const std::size_t pixel_count =
        static_cast<std::size_t>(header.width) * static_cast<std::size_t>(header.height);
    decoded.pixels.resize(pixel_count * 3);
    std::vector<std::uint8_t> channels(static_cast<std::size_t>(header.width) * 4);

    for (std::uint32_t row = 0; row < header.height; ++row) {
        std::array<std::uint8_t, 4> first{};
        if (!read_bytes(bytes, position, first.data(), first.size())) {
            error = "HDR: truncated scanline";
            return false;
        }
        float* pixels = decoded.pixels.data() + static_cast<std::size_t>(row) * header.width * 3;
        if (!decode_scanline(bytes, position, header.width, first.data(), header.exposure,
                             channels.data(), pixels, error)) {
            return false;
        }
    }

    image = std::move(decoded);
    return true;
}

}  // namespace aurora::asset
