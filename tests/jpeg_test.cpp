#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "asset/image.hpp"
#include "harness.hpp"

namespace {

std::vector<std::uint8_t> read_fixture(const std::filesystem::path& relative) {
    const std::filesystem::path path = std::filesystem::path(AURORA_TEST_FIXTURES_DIR) / relative;
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return {};
    }
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file),
                                     std::istreambuf_iterator<char>());
}

std::vector<std::uint8_t> read_jpeg(const char* name) {
    return read_fixture(std::filesystem::path("jpeg") / name);
}

struct Rgba {
    int red;
    int green;
    int blue;
    int alpha;
};

Rgba pixel_at(const aurora::asset::Image& image, std::uint32_t x, std::uint32_t y) {
    const std::size_t index = (static_cast<std::size_t>(y) * image.width + x) * 4;
    return {image.pixels[index], image.pixels[index + 1], image.pixels[index + 2],
            image.pixels[index + 3]};
}

bool close_to(Rgba actual, Rgba expected, int tolerance) {
    const bool close = std::abs(actual.red - expected.red) <= tolerance &&
                       std::abs(actual.green - expected.green) <= tolerance &&
                       std::abs(actual.blue - expected.blue) <= tolerance &&
                       actual.alpha == expected.alpha;
    if (!close) {
        std::fprintf(stderr, "  actual %d,%d,%d,%d expected %d,%d,%d,%d\n", actual.red,
                     actual.green, actual.blue, actual.alpha, expected.red, expected.green,
                     expected.blue, expected.alpha);
    }
    return close;
}

bool decode(const char* name, aurora::asset::Image& image) {
    const std::vector<std::uint8_t> bytes = read_jpeg(name);
    std::string error;
    const bool decoded = aurora::asset::decode_jpeg(bytes, image, error);
    if (!decoded) {
        std::fprintf(stderr, "%s: %s\n", name, error.c_str());
    }
    return decoded;
}

struct FlatCase {
    const char* name;
    Rgba red;
    Rgba green;
    Rgba blue;
    Rgba white;
};

}  // namespace

AURORA_TEST(jpeg_decodes_baseline_420_422_and_444) {
    const FlatCase cases[] = {
        {"baseline-420.jpg",
         {254, 0, 0, 255},
         {0, 255, 1, 255},
         {0, 0, 254, 255},
         {255, 255, 255, 255}},
        {"baseline-422.jpg",
         {254, 0, 0, 255},
         {0, 255, 1, 255},
         {0, 0, 254, 255},
         {255, 255, 255, 255}},
        {"baseline-444.jpg",
         {254, 0, 0, 255},
         {0, 255, 1, 255},
         {0, 0, 254, 255},
         {255, 255, 255, 255}},
    };
    for (const FlatCase& expected : cases) {
        aurora::asset::Image image;
        CHECK(decode(expected.name, image));
        CHECK_EQ(image.width, 64U);
        CHECK_EQ(image.height, 48U);
        CHECK(close_to(pixel_at(image, 16, 12), expected.red, 3));
        CHECK(close_to(pixel_at(image, 48, 12), expected.green, 3));
        CHECK(close_to(pixel_at(image, 16, 36), expected.blue, 3));
        CHECK(close_to(pixel_at(image, 48, 36), expected.white, 3));
    }
}

AURORA_TEST(jpeg_decodes_restart_markers) {
    aurora::asset::Image restarted;
    CHECK(decode("restart-420.jpg", restarted));
    aurora::asset::Image baseline;
    CHECK(decode("baseline-420.jpg", baseline));
    CHECK_EQ(restarted.width, baseline.width);
    CHECK_EQ(restarted.height, baseline.height);
    CHECK(restarted.pixels == baseline.pixels);
}

AURORA_TEST(jpeg_decodes_grayscale) {
    aurora::asset::Image image;
    CHECK(decode("grayscale.jpg", image));
    CHECK_EQ(image.width, 64U);
    CHECK_EQ(image.height, 48U);
    CHECK(close_to(pixel_at(image, 16, 12), {88, 88, 88, 255}, 2));
    CHECK(close_to(pixel_at(image, 48, 12), {216, 216, 216, 255}, 2));
    CHECK(close_to(pixel_at(image, 16, 36), {136, 136, 136, 255}, 2));
    CHECK(close_to(pixel_at(image, 48, 36), {8, 8, 8, 255}, 2));
}

AURORA_TEST(jpeg_decodes_a_real_photograph) {
    struct Point {
        std::uint32_t x;
        std::uint32_t y;
        Rgba expected;
    };
    const Point points[] = {
        {0, 0, {48, 47, 45, 255}},
        {113, 74, {244, 45, 52, 255}},
        {226, 148, {39, 46, 38, 255}},
    };
    for (const char* name : {"testorig.jpg", "testimgint.jpg"}) {
        aurora::asset::Image image;
        CHECK(decode(name, image));
        CHECK_EQ(image.width, 227U);
        CHECK_EQ(image.height, 149U);
        for (const Point& point : points) {
            CHECK(close_to(pixel_at(image, point.x, point.y), point.expected, 5));
        }
    }
}

AURORA_TEST(jpeg_rejects_unsupported_encodings_clearly) {
    struct Case {
        const char* name;
        const char* message;
    };
    const Case cases[] = {
        {"progressive-444.jpg", "progressive"},
        {"testimgari.jpg", "arithmetic"},
        {"cmyk.jpg", "four-component"},
        {"twelve-bit.jpg", "8-bit"},
        {"sixteen-bit-dqt.jpg", "16-bit"},
        {"sof1.jpg", "SOF1"},
        {"truncated.jpg", ""},
    };
    for (const Case& expected : cases) {
        const std::vector<std::uint8_t> bytes = read_jpeg(expected.name);
        CHECK(!bytes.empty());
        aurora::asset::Image image;
        std::string error;
        CHECK(!aurora::asset::decode_jpeg(bytes, image, error));
        CHECK(!error.empty());
        if (expected.message[0] != '\0') {
            CHECK(error.find(expected.message) != std::string::npos);
        }
    }
}

AURORA_TEST(image_sniffing_checks_the_declared_mime_type) {
    const std::vector<std::uint8_t> png = read_fixture("pngsuite/basn2c08.png");
    const std::vector<std::uint8_t> jpeg = read_jpeg("baseline-444.jpg");
    aurora::asset::Image image;
    std::string error;
    CHECK(aurora::asset::decode_image(png, "image/png", image, error));
    CHECK_EQ(image.width, 32U);
    CHECK(aurora::asset::decode_image(jpeg, "image/jpeg", image, error));
    CHECK_EQ(image.width, 64U);

    error.clear();
    CHECK(!aurora::asset::decode_image(png, "image/jpeg", image, error));
    CHECK(error.find("MIME") != std::string::npos);
    error.clear();
    const std::uint8_t unknown[] = {0x00, 0x01, 0x02};
    CHECK(!aurora::asset::decode_image(unknown, "", image, error));
    CHECK(error.find("unsupported image format") != std::string::npos);
}
