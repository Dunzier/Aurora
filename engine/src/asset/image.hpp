#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace aurora::asset {

// Bounds applied to every decoded image so an adversarial asset cannot use a
// small file to allocate unbounded memory. The pixel limit bounds RGBA output
// to 256 MiB.
constexpr std::uint32_t kMaxImageDimension = 16384;
constexpr std::size_t kMaxImagePixels = 64U * 1024U * 1024U;

// A decoded image as 8-bit RGBA, top-left origin, tightly packed. glTF
// base-colour textures are sRGB-encoded RGB with linear alpha; the engine
// uploads the pixels as an sRGB texture.
struct Image {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> pixels;

    [[nodiscard]] bool empty() const noexcept {
        return width == 0 || height == 0 || pixels.empty();
    }
};

// A decoded HDR image as linear RGB floats, top-left origin, tightly packed
// with three floats per pixel. Radiance RGBE files decode here; glTF textures
// stay 8-bit Images. The pixel limit bounds RGB float output to 192 MiB.
constexpr std::size_t kMaxHdrPixels = 16U * 1024U * 1024U;

struct FloatImage {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<float> pixels;
};

// Decodes a PNG image from its file bytes. The supported subset is 8-bit
// colour types 0, 2, 3, 4, and 6, non-interlaced, filter types 0-4, PLTE and
// tRNS, zlib/DEFLATE with Adler-32, and multiple IDAT chunks. It rejects
// 16-bit samples, Adam7 interlacing, and unknown critical chunks with a
// descriptive error.
[[nodiscard]] bool decode_png(std::span<const std::uint8_t> bytes, Image& image,
                              std::string& error);

// Decodes a baseline JPEG image from its file bytes.
[[nodiscard]] bool decode_jpeg(std::span<const std::uint8_t> bytes, Image& image,
                               std::string& error);

// Decodes a Radiance RGBE (.hdr) image from its file bytes. It supports the
// #?RADIANCE and #?RGBE magic lines, FORMAT=32-bit_rle_rgbe, flat and new-style
// RLE scanlines, and divides decoded pixels by EXPOSURE; COLORCORR and other
// header variables are ignored. XYZE, old-style RLE, malformed, truncated, and
// oversized inputs are rejected with a descriptive error.
[[nodiscard]] bool decode_hdr(std::span<const std::uint8_t> bytes, FloatImage& image,
                              std::string& error);

// Identifies the image format from its magic bytes and decodes it. `mime_type`
// may be empty; when present it must be "image/png" or "image/jpeg" and must
// match the bytes.
[[nodiscard]] bool decode_image(std::span<const std::uint8_t> bytes, std::string_view mime_type,
                                Image& image, std::string& error);

}  // namespace aurora::asset
