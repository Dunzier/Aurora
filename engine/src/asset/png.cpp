#include "image.hpp"

#include <array>
#include <cstring>

#include "inflate.hpp"

namespace aurora::asset {
namespace {

constexpr std::array<std::uint8_t, 8> kSignature = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};

constexpr std::uint32_t kPalette = 0x504C5445;       // PLTE
constexpr std::uint32_t kImageData = 0x49444154;     // IDAT
constexpr std::uint32_t kEnd = 0x49454E44;           // IEND
constexpr std::uint32_t kHeader = 0x49484452;        // IHDR
constexpr std::uint32_t kTransparency = 0x74524E53;  // tRNS

std::uint32_t read_be32(const std::uint8_t* bytes) noexcept {
    return (static_cast<std::uint32_t>(bytes[0]) << 24U) |
           (static_cast<std::uint32_t>(bytes[1]) << 16U) |
           (static_cast<std::uint32_t>(bytes[2]) << 8U) | static_cast<std::uint32_t>(bytes[3]);
}

std::uint32_t chunk_type(const std::uint8_t* bytes) noexcept {
    return read_be32(bytes);
}

bool is_critical(std::uint32_t type) noexcept {
    return (type & 0x20000000U) == 0;
}

std::string chunk_name(std::uint32_t type) {
    std::string name(4, ' ');
    for (int index = 0; index < 4; ++index) {
        name[static_cast<std::size_t>(index)] =
            static_cast<char>((type >> (24 - 8 * index)) & 0xFFU);
    }
    return name;
}

std::uint32_t crc32(std::uint32_t crc, const std::uint8_t* data, std::size_t size) noexcept {
    static const std::array<std::uint32_t, 256> table = [] {
        std::array<std::uint32_t, 256> result{};
        for (std::uint32_t index = 0; index < 256; ++index) {
            std::uint32_t value = index;
            for (int bit = 0; bit < 8; ++bit) {
                value = (value & 1U) != 0 ? 0xEDB88320U ^ (value >> 1U) : value >> 1U;
            }
            result[index] = value;
        }
        return result;
    }();

    for (std::size_t index = 0; index < size; ++index) {
        crc = table[(crc ^ data[index]) & 0xFFU] ^ (crc >> 8U);
    }
    return crc;
}

bool check_chunk_crc(std::uint32_t type, const std::uint8_t* data, std::uint32_t length,
                     std::uint32_t expected, std::string& error) {
    std::uint32_t crc = 0xFFFFFFFFU;
    std::array<std::uint8_t, 4> type_bytes{};
    for (int index = 0; index < 4; ++index) {
        type_bytes[static_cast<std::size_t>(index)] =
            static_cast<std::uint8_t>((type >> (24 - 8 * index)) & 0xFFU);
    }
    crc = crc32(crc, type_bytes.data(), type_bytes.size());
    crc = crc32(crc, data, length);
    crc ^= 0xFFFFFFFFU;
    if (crc != expected) {
        error = "PNG: chunk CRC mismatch in " + chunk_name(type);
        return false;
    }
    return true;
}

struct Header {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint8_t bit_depth = 0;
    std::uint8_t color_type = 0;
    std::uint8_t compression = 0;
    std::uint8_t filter = 0;
    std::uint8_t interlace = 0;
};

bool parse_header(std::span<const std::uint8_t> data, Header& header, std::string& error) {
    if (data.size() != 13) {
        error = "PNG: IHDR chunk has the wrong length";
        return false;
    }
    header.width = read_be32(data.data());
    header.height = read_be32(data.data() + 4);
    header.bit_depth = data[8];
    header.color_type = data[9];
    header.compression = data[10];
    header.filter = data[11];
    header.interlace = data[12];

    if (header.width == 0 || header.height == 0) {
        error = "PNG: image dimensions must be positive";
        return false;
    }
    if (header.width > kMaxImageDimension || header.height > kMaxImageDimension) {
        error = "PNG: image dimensions exceed the 16384-pixel limit";
        return false;
    }
    if (static_cast<std::uint64_t>(header.width) * header.height > kMaxImagePixels) {
        error = "PNG: image exceeds the 64-million-pixel limit";
        return false;
    }
    if (header.bit_depth != 8) {
        error = "PNG: only 8-bit samples are supported (found " + std::to_string(header.bit_depth) +
                "-bit)";
        return false;
    }
    switch (header.color_type) {
        case 0:
        case 2:
        case 3:
        case 4:
        case 6:
            break;
        default:
            error = "PNG: invalid colour type " + std::to_string(header.color_type);
            return false;
    }
    if (header.compression != 0) {
        error = "PNG: unsupported compression method " + std::to_string(header.compression);
        return false;
    }
    if (header.filter != 0) {
        error = "PNG: unsupported filter method " + std::to_string(header.filter);
        return false;
    }
    if (header.interlace == 1) {
        error = "PNG: Adam7 interlacing is not supported";
        return false;
    }
    if (header.interlace != 0) {
        error = "PNG: unknown interlace method " + std::to_string(header.interlace);
        return false;
    }
    return true;
}

std::size_t bytes_per_pixel(std::uint8_t color_type) noexcept {
    switch (color_type) {
        case 2:
            return 3;
        case 4:
            return 2;
        case 6:
            return 4;
        default:
            return 1;
    }
}

std::uint8_t paeth(std::uint8_t a, std::uint8_t b, std::uint8_t c) noexcept {
    const int p = static_cast<int>(a) + static_cast<int>(b) - static_cast<int>(c);
    const int pa = p > static_cast<int>(a) ? p - static_cast<int>(a) : static_cast<int>(a) - p;
    const int pb = p > static_cast<int>(b) ? p - static_cast<int>(b) : static_cast<int>(b) - p;
    const int pc = p > static_cast<int>(c) ? p - static_cast<int>(c) : static_cast<int>(c) - p;
    if (pa <= pb && pa <= pc) {
        return a;
    }
    if (pb <= pc) {
        return b;
    }
    return c;
}

bool unfilter(std::vector<std::uint8_t>& raw, std::uint32_t width, std::uint32_t height,
              std::size_t bpp, std::string& error) {
    const std::size_t row_bytes = static_cast<std::size_t>(width) * bpp;
    const std::size_t stride = row_bytes + 1;
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::size_t row_start = static_cast<std::size_t>(y) * stride;
        const auto filter = raw[row_start];
        std::uint8_t* row = raw.data() + row_start + 1;
        const std::uint8_t* previous = y > 0 ? raw.data() + row_start - row_bytes : nullptr;
        for (std::size_t x = 0; x < row_bytes; ++x) {
            const std::uint8_t left = x >= bpp ? row[x - bpp] : 0;
            const std::uint8_t above = previous != nullptr ? previous[x] : 0;
            const std::uint8_t upper_left = previous != nullptr && x >= bpp ? previous[x - bpp] : 0;
            switch (filter) {
                case 0:
                    break;
                case 1:
                    row[x] = static_cast<std::uint8_t>(row[x] + left);
                    break;
                case 2:
                    row[x] = static_cast<std::uint8_t>(row[x] + above);
                    break;
                case 3:
                    row[x] = static_cast<std::uint8_t>(
                        row[x] + ((static_cast<unsigned>(left) + above) / 2U));
                    break;
                case 4:
                    row[x] = static_cast<std::uint8_t>(row[x] + paeth(left, above, upper_left));
                    break;
                default:
                    error = "PNG: unknown filter type " + std::to_string(filter) + " in row " +
                            std::to_string(y);
                    return false;
            }
        }
    }
    return true;
}

}  // namespace

bool decode_png(std::span<const std::uint8_t> bytes, Image& image, std::string& error) {
    error.clear();
    image = Image{};
    if (bytes.size() < kSignature.size() ||
        std::memcmp(bytes.data(), kSignature.data(), kSignature.size()) != 0) {
        error = "PNG: missing signature";
        return false;
    }

    Header header;
    bool have_header = false;
    bool have_palette = false;
    bool have_transparency = false;
    bool have_image_data = false;
    bool image_data_ended = false;
    bool have_end = false;
    std::vector<std::uint8_t> palette;
    std::vector<std::uint8_t> transparency;
    std::vector<std::uint8_t> compressed;

    std::size_t position = kSignature.size();
    while (position < bytes.size()) {
        if (bytes.size() - position < 12) {
            error = "PNG: truncated chunk header";
            return false;
        }
        const std::uint32_t length = read_be32(bytes.data() + position);
        const std::uint32_t type = chunk_type(bytes.data() + position + 4);
        if (bytes.size() - position - 12 < length) {
            error = "PNG: truncated " + chunk_name(type) + " chunk";
            return false;
        }
        const std::uint8_t* data = bytes.data() + position + 8;
        const std::uint32_t expected_crc = read_be32(data + length);
        if (!check_chunk_crc(type, data, length, expected_crc, error)) {
            return false;
        }

        if (!have_header && type != kHeader) {
            error = "PNG: the first chunk must be IHDR";
            return false;
        }
        if (type == kHeader) {
            if (have_header) {
                error = "PNG: duplicate IHDR chunk";
                return false;
            }
            if (!parse_header({data, length}, header, error)) {
                return false;
            }
            have_header = true;
        } else if (type == kPalette) {
            if (have_palette) {
                error = "PNG: duplicate PLTE chunk";
                return false;
            }
            if (header.color_type == 0 || header.color_type == 4) {
                error = "PNG: PLTE is not allowed for grayscale colour types";
                return false;
            }
            if (have_image_data) {
                error = "PNG: PLTE must appear before IDAT";
                return false;
            }
            if (length == 0 || length % 3 != 0 || length > 256 * 3) {
                error = "PNG: PLTE chunk has an invalid length";
                return false;
            }
            palette.assign(data, data + length);
            have_palette = true;
        } else if (type == kTransparency) {
            if (have_transparency) {
                error = "PNG: duplicate tRNS chunk";
                return false;
            }
            if (have_image_data) {
                error = "PNG: tRNS must appear before IDAT";
                return false;
            }
            transparency.assign(data, data + length);
            have_transparency = true;
        } else if (type == kImageData) {
            if (image_data_ended) {
                error = "PNG: IDAT chunks must be consecutive";
                return false;
            }
            have_image_data = true;
            compressed.insert(compressed.end(), data, data + length);
        } else if (type == kEnd) {
            have_end = true;
            break;
        } else if (is_critical(type)) {
            error = "PNG: unsupported critical chunk " + chunk_name(type);
            return false;
        }

        if (type != kImageData && have_image_data) {
            image_data_ended = true;
        }
        position += 12 + static_cast<std::size_t>(length);
    }

    if (!have_header) {
        error = "PNG: missing IHDR chunk";
        return false;
    }
    if (!have_image_data) {
        error = "PNG: missing IDAT chunk";
        return false;
    }
    if (!have_end) {
        error = "PNG: missing IEND chunk";
        return false;
    }
    if (header.color_type == 3 && !have_palette) {
        error = "PNG: indexed-colour images require a PLTE chunk";
        return false;
    }
    if (transparency.size() != 0) {
        if (header.color_type == 4 || header.color_type == 6) {
            error = "PNG: tRNS is not allowed with an alpha channel";
            return false;
        }
        if (header.color_type == 0 && transparency.size() != 2) {
            error = "PNG: grayscale tRNS must contain one 16-bit sample";
            return false;
        }
        if (header.color_type == 2 && transparency.size() != 6) {
            error = "PNG: truecolour tRNS must contain three 16-bit samples";
            return false;
        }
        if (header.color_type == 3 && transparency.size() > palette.size() / 3) {
            error = "PNG: tRNS has more entries than the palette";
            return false;
        }
    }

    const std::size_t bpp = bytes_per_pixel(header.color_type);
    const std::size_t row_bytes = static_cast<std::size_t>(header.width) * bpp;
    const std::size_t stride = row_bytes + 1;
    const std::size_t expected_size = stride * header.height;

    std::vector<std::uint8_t> raw;
    if (!inflate_zlib(compressed, expected_size, raw, error)) {
        return false;
    }
    if (raw.size() != expected_size) {
        error = "PNG: image data is truncated";
        return false;
    }
    if (!unfilter(raw, header.width, header.height, bpp, error)) {
        return false;
    }

    image.width = header.width;
    image.height = header.height;
    image.pixels.resize(static_cast<std::size_t>(header.width) * header.height * 4);

    const std::uint8_t* row = raw.data() + 1;
    const std::size_t pixel_stride = stride;
    const std::uint16_t transparent_gray =
        transparency.size() == 2
            ? static_cast<std::uint16_t>((transparency[0] << 8U) | transparency[1])
            : 0;
    const std::uint16_t transparent_red =
        transparency.size() == 6
            ? static_cast<std::uint16_t>((transparency[0] << 8U) | transparency[1])
            : 0;
    const std::uint16_t transparent_green =
        transparency.size() == 6
            ? static_cast<std::uint16_t>((transparency[2] << 8U) | transparency[3])
            : 0;
    const std::uint16_t transparent_blue =
        transparency.size() == 6
            ? static_cast<std::uint16_t>((transparency[4] << 8U) | transparency[5])
            : 0;

    for (std::uint32_t y = 0; y < header.height; ++y) {
        for (std::uint32_t x = 0; x < header.width; ++x) {
            const std::uint8_t* source = row + static_cast<std::size_t>(x) * bpp;
            std::uint8_t red = 0;
            std::uint8_t green = 0;
            std::uint8_t blue = 0;
            std::uint8_t alpha = 255;
            switch (header.color_type) {
                case 0:
                    red = green = blue = source[0];
                    if (transparency.size() == 2 && source[0] == transparent_gray) {
                        alpha = 0;
                    }
                    break;
                case 2:
                    red = source[0];
                    green = source[1];
                    blue = source[2];
                    if (transparency.size() == 6 && red == transparent_red &&
                        green == transparent_green && blue == transparent_blue) {
                        alpha = 0;
                    }
                    break;
                case 3: {
                    const std::size_t index = source[0];
                    const std::size_t entries = palette.size() / 3;
                    if (index < entries) {
                        red = palette[index * 3];
                        green = palette[index * 3 + 1];
                        blue = palette[index * 3 + 2];
                        if (index < transparency.size()) {
                            alpha = transparency[index];
                        }
                    }
                    break;
                }
                case 4:
                    red = green = blue = source[0];
                    alpha = source[1];
                    break;
                case 6:
                    red = source[0];
                    green = source[1];
                    blue = source[2];
                    alpha = source[3];
                    break;
                default:
                    break;
            }
            const std::size_t output_index = (static_cast<std::size_t>(y) * header.width + x) * 4;
            image.pixels[output_index] = red;
            image.pixels[output_index + 1] = green;
            image.pixels[output_index + 2] = blue;
            image.pixels[output_index + 3] = alpha;
        }
        row += pixel_stride;
    }
    return true;
}

}  // namespace aurora::asset
