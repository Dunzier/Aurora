#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "asset/image.hpp"
#include "harness.hpp"

namespace {

using aurora::asset::FloatImage;

std::vector<std::uint8_t> bytes_of(std::string_view text) {
    return std::vector<std::uint8_t>(text.begin(), text.end());
}

void append(std::vector<std::uint8_t>& bytes, std::initializer_list<std::uint8_t> values) {
    bytes.insert(bytes.end(), values.begin(), values.end());
}

// A Radiance header ending with the resolution line. `variables` carries extra
// header lines such as EXPOSURE or COLORCORR.
std::vector<std::uint8_t> header(std::string_view resolution, std::string_view variables = "") {
    std::vector<std::uint8_t> bytes = bytes_of("#?RADIANCE\n");
    if (!variables.empty()) {
        const std::vector<std::uint8_t> extra = bytes_of(std::string(variables) + "\n");
        bytes.insert(bytes.end(), extra.begin(), extra.end());
    }
    const std::vector<std::uint8_t> format = bytes_of("FORMAT=32-bit_rle_rgbe\n\n");
    bytes.insert(bytes.end(), format.begin(), format.end());
    const std::vector<std::uint8_t> line = bytes_of(std::string(resolution) + "\n");
    bytes.insert(bytes.end(), line.begin(), line.end());
    return bytes;
}

float channel_at(const FloatImage& image, std::uint32_t x, std::uint32_t y, std::size_t channel) {
    return image.pixels[(static_cast<std::size_t>(y) * image.width + x) * 3 + channel];
}

bool decode(std::vector<std::uint8_t> bytes, FloatImage& image) {
    std::string error;
    const bool decoded = aurora::asset::decode_hdr(bytes, image, error);
    if (!decoded) {
        std::fprintf(stderr, "%s\n", error.c_str());
    }
    return decoded;
}

std::string error_of(std::vector<std::uint8_t> bytes) {
    FloatImage image;
    std::string error;
    if (aurora::asset::decode_hdr(bytes, image, error)) {
        return {};
    }
    return error;
}

bool mentions(std::string_view error, std::string_view needle) {
    return error.find(needle) != std::string_view::npos;
}

std::vector<std::uint8_t> read_asset(const std::filesystem::path& relative) {
    const std::filesystem::path path = std::filesystem::path(AURORA_ASSETS_DIR) / relative;
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return {};
    }
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file),
                                     std::istreambuf_iterator<char>());
}

}  // namespace

AURORA_TEST(hdr_decodes_flat_scanlines) {
    std::vector<std::uint8_t> bytes = header("-Y 2 +X 3");
    // Two rows of three flat RGBE pixels.
    append(bytes, {128, 64, 32, 129, 0, 0, 0, 0, 255, 255, 255, 128});
    append(bytes, {128, 0, 0, 128, 1, 2, 3, 0, 4, 5, 6, 0});

    FloatImage image;
    CHECK(decode(std::move(bytes), image));
    CHECK_EQ(image.width, 3U);
    CHECK_EQ(image.height, 2U);
    CHECK_EQ(image.pixels.size(), std::size_t{18});
    if (image.pixels.size() != 18) {
        return;
    }

    // Each channel decodes as (byte + 0.5) * 2^(exponent - 136); a zero
    // exponent encodes black.
    CHECK_NEAR(channel_at(image, 0, 0, 0), 1.00390625, 1e-6);
    CHECK_NEAR(channel_at(image, 0, 0, 1), 0.50390625, 1e-6);
    CHECK_NEAR(channel_at(image, 0, 0, 2), 0.25390625, 1e-6);
    CHECK_NEAR(channel_at(image, 1, 0, 0), 0.0, 1e-9);
    CHECK_NEAR(channel_at(image, 2, 0, 0), 0.998046875, 1e-6);
    CHECK_NEAR(channel_at(image, 0, 1, 0), 0.501953125, 1e-6);
    CHECK_NEAR(channel_at(image, 1, 1, 0), 0.0, 1e-9);
    CHECK_NEAR(channel_at(image, 2, 1, 0), 0.0, 1e-9);
}

AURORA_TEST(hdr_decodes_new_style_rle_scanlines) {
    std::vector<std::uint8_t> bytes = header("-Y 2 +X 8");
    // Row 0 is new-style RLE: the 2,2 signature and width, then literal and
    // repeated runs across the four channel planes.
    append(bytes, {2, 2, 0, 8});
    append(bytes, {8, 10, 20, 30, 40, 50, 60, 70, 80});  // red literals
    append(bytes, {136, 32});                            // green: 8 repeats
    append(bytes, {4, 1, 2, 3, 4, 132, 9});              // blue: 4 literals, 4 repeats
    append(bytes, {136, 129});                           // exponent: 8 repeats
    // Row 1 is flat even though the image is wide enough for RLE.
    for (int pixel = 0; pixel < 8; ++pixel) {
        append(bytes, {128, 64, 32, 129});
    }

    FloatImage image;
    CHECK(decode(std::move(bytes), image));
    CHECK_EQ(image.width, 8U);
    CHECK_EQ(image.height, 2U);
    CHECK_EQ(image.pixels.size(), std::size_t{48});
    if (image.pixels.size() != 48) {
        return;
    }
    CHECK_NEAR(channel_at(image, 0, 0, 0), 10.5 / 128.0, 1e-6);
    CHECK_NEAR(channel_at(image, 0, 0, 1), 32.5 / 128.0, 1e-6);
    CHECK_NEAR(channel_at(image, 0, 0, 2), 1.5 / 128.0, 1e-6);
    CHECK_NEAR(channel_at(image, 4, 0, 0), 50.5 / 128.0, 1e-6);
    CHECK_NEAR(channel_at(image, 4, 0, 1), 32.5 / 128.0, 1e-6);
    CHECK_NEAR(channel_at(image, 4, 0, 2), 9.5 / 128.0, 1e-6);
    CHECK_NEAR(channel_at(image, 7, 0, 0), 80.5 / 128.0, 1e-6);
    CHECK_NEAR(channel_at(image, 7, 0, 2), 9.5 / 128.0, 1e-6);
    CHECK_NEAR(channel_at(image, 7, 1, 0), 1.00390625, 1e-6);
    CHECK_NEAR(channel_at(image, 0, 1, 1), 0.50390625, 1e-6);
}

AURORA_TEST(hdr_honours_exposure_and_ignores_colorcorr) {
    std::vector<std::uint8_t> bytes = header("-Y 1 +X 3", "EXPOSURE=2.0\nCOLORCORR=1.5,1.5,1.5");
    append(bytes, {128, 64, 32, 129, 128, 64, 32, 129, 128, 64, 32, 129});

    FloatImage image;
    CHECK(decode(std::move(bytes), image));
    CHECK_EQ(image.width, 3U);
    CHECK_EQ(image.height, 1U);
    if (image.pixels.size() != 9) {
        return;
    }
    // EXPOSURE divides the stored radiance; COLORCORR does not apply.
    CHECK_NEAR(channel_at(image, 0, 0, 0), 0.501953125, 1e-6);
    CHECK_NEAR(channel_at(image, 0, 0, 1), 0.251953125, 1e-6);
    CHECK_NEAR(channel_at(image, 0, 0, 2), 0.126953125, 1e-6);

    CHECK(mentions(error_of(header("-Y 1 +X 3", "EXPOSURE=0")), "EXPOSURE"));
    CHECK(mentions(error_of(header("-Y 1 +X 3", "EXPOSURE=nope")), "EXPOSURE"));
}

AURORA_TEST(hdr_rejects_bad_magic_and_format) {
    const auto magic = bytes_of("#?XYZ\nFORMAT=32-bit_rle_rgbe\n\n-Y 1 +X 3\n");
    CHECK(mentions(error_of(magic), "magic"));

    const auto xyze = bytes_of("#?RADIANCE\nFORMAT=32-bit_rle_xyze\n\n-Y 1 +X 3\n");
    CHECK(mentions(error_of(xyze), "XYZE"));

    const auto unsupported = bytes_of("#?RADIANCE\nFORMAT=32-bit_rle_rgb\n\n-Y 1 +X 3\n");
    CHECK(mentions(error_of(unsupported), "FORMAT"));

    const auto missing = bytes_of("#?RADIANCE\nEXPOSURE=1.0\n\n-Y 1 +X 3\n");
    CHECK(mentions(error_of(missing), "FORMAT=32-bit_rle_rgbe"));
}

AURORA_TEST(hdr_rejects_truncated_input) {
    std::vector<std::uint8_t> flat = header("-Y 1 +X 3");
    append(flat, {128, 64, 32, 129, 1, 2});
    CHECK(mentions(error_of(std::move(flat)), "truncated"));

    std::vector<std::uint8_t> rle = header("-Y 1 +X 8");
    append(rle, {2, 2, 0, 8});
    append(rle, {8, 10, 20, 30});
    CHECK(mentions(error_of(std::move(rle)), "truncated"));

    const auto header_only = bytes_of("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n");
    CHECK(mentions(error_of(header_only), "truncated"));

    const auto no_resolution = bytes_of("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n");
    CHECK(mentions(error_of(no_resolution), "truncated"));
}

AURORA_TEST(hdr_rejects_old_style_rle) {
    // A marker at the start of a scanline.
    std::vector<std::uint8_t> leading = header("-Y 1 +X 3");
    append(leading, {1, 1, 1, 2, 0, 0, 0, 0, 0, 0, 0, 0});
    CHECK(mentions(error_of(std::move(leading)), "old-style"));

    // Markers may also follow literal pixels, repeating the previous one.
    std::vector<std::uint8_t> mid_scanline = header("-Y 1 +X 3");
    append(mid_scanline, {10, 20, 30, 129, 40, 50, 60, 129, 1, 1, 1, 1});
    CHECK(mentions(error_of(std::move(mid_scanline)), "old-style"));
}

AURORA_TEST(hdr_rejects_oversized_images) {
    const auto too_many_pixels =
        bytes_of("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 4096 +X 8192\n");
    CHECK(mentions(error_of(too_many_pixels), "pixel"));
    const auto just_over_the_cap =
        bytes_of("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 1 +X 16777217\n");
    CHECK(mentions(error_of(just_over_the_cap), "pixel"));
    const auto empty = bytes_of("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 0 +X 3\n");
    CHECK(mentions(error_of(empty), "positive"));
}

AURORA_TEST(hdr_rejects_malformed_scanlines_and_headers) {
    std::vector<std::uint8_t> mismatch = header("-Y 1 +X 8");
    append(mismatch, {2, 2, 0, 7});
    CHECK(mentions(error_of(std::move(mismatch)), "does not match"));

    std::vector<std::uint8_t> zero_run = header("-Y 1 +X 8");
    append(zero_run, {2, 2, 0, 8, 0});
    CHECK(mentions(error_of(std::move(zero_run)), "zero length"));

    const auto orientation = bytes_of("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n+Y 1 +X 3\n");
    CHECK(mentions(error_of(orientation), "orientation"));

    const auto garbage = bytes_of("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\nnonsense\n\n-Y 1 +X 3\n");
    CHECK(mentions(error_of(garbage), "malformed header"));
}

AURORA_TEST(hdr_fixture_is_a_blue_sky_with_a_bright_lobe) {
    const std::vector<std::uint8_t> bytes = read_asset("fixtures/ibl-sky.hdr");
    CHECK(!bytes.empty());

    FloatImage image;
    CHECK(decode(bytes, image));
    CHECK_EQ(image.width, 64U);
    CHECK_EQ(image.height, 32U);
    if (image.width != 64 || image.height != 32) {
        return;
    }

    // The upper hemisphere is a blue gradient: blue dominates, and the zenith
    // is darker than the horizon.
    CHECK(channel_at(image, 32, 4, 2) > channel_at(image, 32, 4, 1));
    CHECK(channel_at(image, 32, 4, 1) > channel_at(image, 32, 4, 0));
    CHECK(channel_at(image, 32, 0, 2) < channel_at(image, 32, 15, 2));

    // The ground is dark and neutral.
    CHECK(channel_at(image, 32, 30, 0) < 0.05F);
    CHECK(channel_at(image, 32, 30, 1) < 0.05F);
    CHECK(channel_at(image, 32, 30, 2) < 0.05F);

    // The lobe is the brightest region, centred on the authored direction:
    // azimuth 0 (+Z), 30 degrees above the horizon, at u = 0.5 and v = 1/3.
    std::uint32_t brightest_x = 0;
    std::uint32_t brightest_y = 0;
    float brightest = 0.0F;
    for (std::uint32_t y = 0; y < image.height; ++y) {
        for (std::uint32_t x = 0; x < image.width; ++x) {
            const float luminance = channel_at(image, x, y, 0) + channel_at(image, x, y, 1) +
                                    channel_at(image, x, y, 2);
            if (luminance > brightest) {
                brightest = luminance;
                brightest_x = x;
                brightest_y = y;
            }
        }
    }
    CHECK(brightest > 50.0F);
    CHECK(brightest_x >= 30 && brightest_x <= 33);
    CHECK(brightest_y >= 9 && brightest_y <= 12);
}
