#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "asset/image.hpp"
#include "harness.hpp"

namespace {

constexpr std::uint32_t kFixtureWidth = 32;
constexpr std::uint32_t kFixtureHeight = 32;

std::vector<std::uint8_t> read_fixture(const char* name) {
    const std::filesystem::path path =
        std::filesystem::path(AURORA_TEST_FIXTURES_DIR) / "pngsuite" / name;
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return {};
    }
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file),
                                     std::istreambuf_iterator<char>());
}

struct Rgba {
    std::uint8_t red;
    std::uint8_t green;
    std::uint8_t blue;
    std::uint8_t alpha;
};

Rgba pixel_at(const aurora::asset::Image& image, std::uint32_t x, std::uint32_t y) {
    const std::size_t index = (static_cast<std::size_t>(y) * image.width + x) * 4;
    return {image.pixels[index], image.pixels[index + 1], image.pixels[index + 2],
            image.pixels[index + 3]};
}

bool decode(const char* name, aurora::asset::Image& image) {
    const std::vector<std::uint8_t> bytes = read_fixture(name);
    std::string error;
    const bool decoded = aurora::asset::decode_png(bytes, image, error);
    if (!decoded) {
        std::fprintf(stderr, "%s: %s\n", name, error.c_str());
    }
    return decoded;
}

}  // namespace

AURORA_TEST(png_decodes_every_supported_colour_type) {
    struct Expected {
        const char* name;
        Rgba top_left;
        Rgba middle;
        Rgba bottom_right;
    };
    const Expected cases[] = {
        {"basn0g08.png", {0, 0, 0, 255}, {18, 18, 18, 255}, {3, 3, 3, 255}},
        {"basn2c08.png", {255, 255, 255, 255}, {239, 255, 255, 255}, {0, 0, 0, 255}},
        {"basn3p08.png", {1, 0, 0, 255}, {1, 255, 1, 255}, {255, 254, 255, 255}},
        {"basn4a08.png", {255, 255, 255, 0}, {123, 123, 123, 131}, {0, 0, 0, 255}},
        {"basn6a08.png", {255, 0, 8, 0}, {4, 255, 0, 131}, {0, 32, 255, 255}},
    };

    for (const Expected& expected : cases) {
        aurora::asset::Image image;
        CHECK(decode(expected.name, image));
        CHECK_EQ(image.width, kFixtureWidth);
        CHECK_EQ(image.height, kFixtureHeight);
        const Rgba top_left = pixel_at(image, 0, 0);
        const Rgba middle = pixel_at(image, 16, 16);
        const Rgba bottom_right = pixel_at(image, 31, 31);
        CHECK(top_left.red == expected.top_left.red && top_left.green == expected.top_left.green &&
              top_left.blue == expected.top_left.blue && top_left.alpha == expected.top_left.alpha);
        CHECK(middle.red == expected.middle.red && middle.green == expected.middle.green &&
              middle.blue == expected.middle.blue && middle.alpha == expected.middle.alpha);
        CHECK(bottom_right.red == expected.bottom_right.red &&
              bottom_right.green == expected.bottom_right.green &&
              bottom_right.blue == expected.bottom_right.blue &&
              bottom_right.alpha == expected.bottom_right.alpha);
    }
}

AURORA_TEST(png_honours_palette_and_truecolour_transparency) {
    aurora::asset::Image palette;
    CHECK(decode("tbwn3p08.png", palette));
    const Rgba transparent = pixel_at(palette, 0, 0);
    CHECK_EQ(transparent.red, 255);
    CHECK_EQ(transparent.green, 255);
    CHECK_EQ(transparent.blue, 255);
    CHECK_EQ(transparent.alpha, 0);
    const Rgba opaque = pixel_at(palette, 8, 8);
    CHECK_EQ(opaque.red, 178);
    CHECK_EQ(opaque.green, 15);
    CHECK_EQ(opaque.blue, 15);
    CHECK_EQ(opaque.alpha, 255);

    aurora::asset::Image truecolour;
    CHECK(decode("tbrn2c08.png", truecolour));
    CHECK_EQ(pixel_at(truecolour, 0, 0).alpha, 0);
    CHECK_EQ(pixel_at(truecolour, 8, 8).alpha, 255);

    aurora::asset::Image grayscale;
    CHECK(decode("grayscale-trns.png", grayscale));
    const Rgba gray_transparent = pixel_at(grayscale, 0, 0);
    CHECK_EQ(gray_transparent.red, 127);
    CHECK_EQ(gray_transparent.alpha, 0);
    CHECK_EQ(pixel_at(grayscale, 8, 8).alpha, 255);
}

AURORA_TEST(png_decodes_all_five_filter_types) {
    const char* names[] = {"f00n2c08.png", "f01n2c08.png", "f02n2c08.png", "f03n2c08.png",
                           "f04n2c08.png"};
    const Rgba expected_middle[] = {
        {0, 0, 0, 255}, {0, 0, 0, 255}, {4, 255, 0, 255}, {4, 255, 0, 255}, {4, 255, 0, 255}};
    for (std::size_t index = 0; index < std::size(names); ++index) {
        aurora::asset::Image image;
        CHECK(decode(names[index], image));
        const Rgba middle = pixel_at(image, 16, 16);
        CHECK(middle.red == expected_middle[index].red &&
              middle.green == expected_middle[index].green &&
              middle.blue == expected_middle[index].blue &&
              middle.alpha == expected_middle[index].alpha);
    }
}

AURORA_TEST(png_accepts_multiple_consecutive_idat_chunks) {
    aurora::asset::Image split;
    CHECK(decode("idat-split.png", split));
    aurora::asset::Image single;
    CHECK(decode("basn6a08.png", single));
    CHECK_EQ(split.width, single.width);
    CHECK_EQ(split.height, single.height);
    CHECK(split.pixels == single.pixels);
}

AURORA_TEST(png_rejects_unsupported_features_and_corrupt_bytes) {
    struct Case {
        const char* name;
        const char* message;
    };
    const Case cases[] = {
        {"basn0g16.png", "8-bit"}, {"basi0g08.png", "Adam7"}, {"unknown-critical.png", "critical"},
        {"bad-crc.png", "CRC"},    {"truncated.png", ""},
    };

    for (const Case& expected : cases) {
        const std::vector<std::uint8_t> bytes = read_fixture(expected.name);
        CHECK(!bytes.empty());
        aurora::asset::Image image;
        std::string error;
        CHECK(!aurora::asset::decode_png(bytes, image, error));
        CHECK(!error.empty());
        if (expected.message[0] != '\0') {
            CHECK(error.find(expected.message) != std::string::npos);
        }
    }
}
