#include "image.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

namespace aurora::asset {
namespace {

constexpr int kMaxBits = 16;

// Natural-order index of each zig-zag index, per ITU T.81 Figure A.6.
constexpr std::array<int, 64> kZigZag = {
    0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
    41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
    30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

struct ByteStream {
    std::span<const std::uint8_t> bytes;
    std::size_t position = 0;

    [[nodiscard]] bool read_u8(std::uint8_t& value) {
        if (position >= bytes.size()) {
            return false;
        }
        value = bytes[position++];
        return true;
    }

    [[nodiscard]] bool read_u16(std::uint16_t& value) {
        std::uint8_t high = 0;
        std::uint8_t low = 0;
        if (!read_u8(high) || !read_u8(low)) {
            return false;
        }
        value = static_cast<std::uint16_t>((static_cast<std::uint16_t>(high) << 8U) | low);
        return true;
    }
};

class EntropyReader {
public:
    explicit EntropyReader(ByteStream& stream) : stream_(stream) {}

    [[nodiscard]] bool read_bit(int& bit) {
        if (bits_left_ == 0) {
            if (!fill()) {
                return false;
            }
        }
        --bits_left_;
        bit = (byte_ >> bits_left_) & 1;
        return true;
    }

    [[nodiscard]] bool read_bits(int count, int& value) {
        value = 0;
        for (int index = 0; index < count; ++index) {
            int bit = 0;
            if (!read_bit(bit)) {
                return false;
            }
            value = (value << 1) | bit;
        }
        return true;
    }

    void align() noexcept {
        bits_left_ = 0;
    }

    // Discards padding bits and consumes the restart marker RST(expected).
    [[nodiscard]] bool consume_restart(int expected, std::string& error) {
        align();
        while (stream_.position < stream_.bytes.size() && stream_.bytes[stream_.position] == 0xFF) {
            ++stream_.position;
        }
        std::uint8_t marker = 0;
        if (!stream_.read_u8(marker) || marker != static_cast<std::uint8_t>(0xD0 + expected)) {
            error = "JPEG: missing restart marker RST" + std::to_string(expected);
            return false;
        }
        return true;
    }

private:
    // Loads the next entropy-coded byte, unhiding stuffed 0xFF bytes. A marker
    // is left unconsumed for the segment parser.
    [[nodiscard]] bool fill() {
        if (stream_.position >= stream_.bytes.size()) {
            return false;
        }
        if (stream_.bytes[stream_.position] != 0xFF) {
            byte_ = stream_.bytes[stream_.position++];
            bits_left_ = 8;
            return true;
        }
        if (stream_.position + 1 >= stream_.bytes.size()) {
            return false;
        }
        if (stream_.bytes[stream_.position + 1] != 0x00) {
            return false;
        }
        stream_.position += 2;
        byte_ = 0xFF;
        bits_left_ = 8;
        return true;
    }

    ByteStream& stream_;
    std::uint8_t byte_ = 0;
    int bits_left_ = 0;
};

struct HuffmanTable {
    bool valid = false;
    std::array<int, kMaxBits + 1> counts{};
    std::array<int, kMaxBits + 1> first_code{};
    std::array<int, kMaxBits + 1> first_symbol{};
    std::vector<std::uint8_t> symbols;

    [[nodiscard]] bool build(const std::uint8_t* data, std::size_t size, std::string& error) {
        valid = false;
        if (size < 16) {
            error = "JPEG: Huffman table is too short";
            return false;
        }
        counts.fill(0);
        std::size_t symbol_count = 0;
        for (int index = 0; index < 16; ++index) {
            counts[static_cast<std::size_t>(index + 1)] = data[index];
            symbol_count += data[index];
        }
        if (size != 16 + symbol_count || symbol_count > 256) {
            error = "JPEG: Huffman table has an invalid symbol count";
            return false;
        }
        int remaining = 1;
        for (int length = 1; length <= kMaxBits; ++length) {
            remaining <<= 1;
            remaining -= counts[static_cast<std::size_t>(length)];
            if (remaining < 0) {
                error = "JPEG: over-subscribed Huffman table";
                return false;
            }
        }

        int code = 0;
        int symbol_index = 0;
        for (int length = 1; length <= kMaxBits; ++length) {
            first_code[static_cast<std::size_t>(length)] = code;
            first_symbol[static_cast<std::size_t>(length)] = symbol_index;
            symbol_index += counts[static_cast<std::size_t>(length)];
            code = (code + counts[static_cast<std::size_t>(length)]) << 1;
        }
        symbols.assign(data + 16, data + size);
        valid = true;
        return true;
    }

    [[nodiscard]] bool decode(EntropyReader& reader, int& symbol) const {
        int code = 0;
        for (int length = 1; length <= kMaxBits; ++length) {
            int bit = 0;
            if (!reader.read_bit(bit)) {
                return false;
            }
            code = (code << 1) | bit;
            const int first = first_code[static_cast<std::size_t>(length)];
            const int count = counts[static_cast<std::size_t>(length)];
            if (code >= first && code < first + count) {
                const auto position = static_cast<std::size_t>(
                    first_symbol[static_cast<std::size_t>(length)] + code - first);
                if (position >= symbols.size()) {
                    return false;
                }
                symbol = symbols[position];
                return true;
            }
        }
        return false;
    }
};

struct QuantTable {
    bool valid = false;
    std::array<int, 64> values{};
};

struct Component {
    std::uint8_t id = 0;
    int horizontal = 1;
    int vertical = 1;
    int quant_table = 0;
    int dc_table = 0;
    int ac_table = 0;
    int dc_predictor = 0;
    int plane_width = 0;
    int plane_height = 0;
    std::vector<std::uint8_t> plane;
    bool decoded = false;
};

int extend(int value, int size) {
    if (size == 0) {
        return 0;
    }
    const int threshold = 1 << (size - 1);
    if (value < threshold) {
        value += (-1 << size) + 1;
    }
    return value;
}

std::uint16_t read_be16(const std::uint8_t* data) noexcept {
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(data[0]) << 8U) | data[1]);
}

const std::array<std::array<double, 8>, 8>& cosine_table() {
    static const std::array<std::array<double, 8>, 8> table = [] {
        std::array<std::array<double, 8>, 8> result{};
        for (int frequency = 0; frequency < 8; ++frequency) {
            for (int sample = 0; sample < 8; ++sample) {
                result[static_cast<std::size_t>(frequency)][static_cast<std::size_t>(sample)] =
                    std::cos((2.0 * sample + 1.0) * frequency * 3.14159265358979323846 / 16.0);
            }
        }
        return result;
    }();
    return table;
}

double scale_factor(int frequency) {
    return frequency == 0 ? 0.70710678118654752440 : 1.0;
}

// Inverse DCT of one dequantised block into an 8x8 sample plane.
void inverse_dct(const std::array<int, 64>& coefficients, std::uint8_t* destination, int stride) {
    const auto& cosine = cosine_table();
    std::array<double, 64> vertical{};
    for (int row = 0; row < 8; ++row) {
        for (int x = 0; x < 8; ++x) {
            double sum = 0.0;
            for (int u = 0; u < 8; ++u) {
                sum += scale_factor(u) * coefficients[static_cast<std::size_t>(row * 8 + u)] *
                       cosine[static_cast<std::size_t>(u)][static_cast<std::size_t>(x)];
            }
            vertical[static_cast<std::size_t>(row * 8 + x)] = 0.5 * sum;
        }
    }

    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            double sum = 0.0;
            for (int v = 0; v < 8; ++v) {
                sum += scale_factor(v) * vertical[static_cast<std::size_t>(v * 8 + x)] *
                       cosine[static_cast<std::size_t>(v)][static_cast<std::size_t>(y)];
            }
            const long value = std::lround(0.5 * sum + 128.0);
            const long clamped = std::clamp(value, 0L, 255L);
            destination[static_cast<std::size_t>(y) * static_cast<std::size_t>(stride) + x] =
                static_cast<std::uint8_t>(clamped);
        }
    }
}

class Decoder {
public:
    [[nodiscard]] bool decode(std::span<const std::uint8_t> bytes, Image& image,
                              std::string& error);

private:
    [[nodiscard]] bool read_marker(ByteStream& stream, std::uint8_t& marker, std::string& error);
    [[nodiscard]] bool read_segment(ByteStream& stream, std::span<const std::uint8_t>& data,
                                    std::string& error);
    [[nodiscard]] bool parse_quantisation(std::span<const std::uint8_t> data, std::string& error);
    [[nodiscard]] bool parse_huffman(std::span<const std::uint8_t> data, std::string& error);
    [[nodiscard]] bool parse_frame(std::span<const std::uint8_t> data, std::string& error);
    [[nodiscard]] bool parse_scan(std::span<const std::uint8_t> data, ByteStream& stream,
                                  std::string& error);
    [[nodiscard]] bool decode_scan(ByteStream& stream, int scan_component_count,
                                   const std::array<int, 4>& scan_components, std::string& error);
    [[nodiscard]] bool decode_block(EntropyReader& reader, int component_index, int block_x,
                                    int block_y, std::string& error);
    [[nodiscard]] bool write_rgba(Image& image, std::string& error) const;

    bool have_frame_ = false;
    bool have_eoi_ = false;
    std::uint16_t width_ = 0;
    std::uint16_t height_ = 0;
    int horizontal_max_ = 1;
    int vertical_max_ = 1;
    int mcu_columns_ = 0;
    int mcu_rows_ = 0;
    int restart_interval_ = 0;
    std::vector<Component> components_;
    std::array<QuantTable, 4> quant_tables_{};
    std::array<HuffmanTable, 4> dc_tables_{};
    std::array<HuffmanTable, 4> ac_tables_{};
};

bool Decoder::read_marker(ByteStream& stream, std::uint8_t& marker, std::string& error) {
    while (stream.position < stream.bytes.size() && stream.bytes[stream.position] != 0xFF) {
        ++stream.position;
    }
    if (stream.position >= stream.bytes.size()) {
        error = "JPEG: missing EOI marker";
        return false;
    }
    while (stream.position < stream.bytes.size() && stream.bytes[stream.position] == 0xFF) {
        ++stream.position;
    }
    if (stream.position >= stream.bytes.size() || !stream.read_u8(marker) || marker == 0x00) {
        error = "JPEG: truncated marker";
        return false;
    }
    return true;
}

bool Decoder::read_segment(ByteStream& stream, std::span<const std::uint8_t>& data,
                           std::string& error) {
    std::uint16_t length = 0;
    if (!stream.read_u16(length) || length < 2) {
        error = "JPEG: invalid segment length";
        return false;
    }
    const std::size_t payload = length - 2U;
    if (payload > stream.bytes.size() - stream.position) {
        error = "JPEG: truncated segment";
        return false;
    }
    data = stream.bytes.subspan(stream.position, payload);
    stream.position += payload;
    return true;
}

bool Decoder::parse_quantisation(std::span<const std::uint8_t> data, std::string& error) {
    std::size_t position = 0;
    while (position < data.size()) {
        const std::uint8_t info = data[position++];
        const int precision = info >> 4;
        const int table = info & 0x0F;
        if (precision == 1) {
            error = "JPEG: 16-bit quantization tables are not supported";
            return false;
        }
        if (precision != 0) {
            error = "JPEG: invalid quantization table precision";
            return false;
        }
        if (table > 3) {
            error = "JPEG: invalid quantization table index";
            return false;
        }
        if (data.size() - position < 64) {
            error = "JPEG: truncated quantization table";
            return false;
        }
        for (int index = 0; index < 64; ++index) {
            quant_tables_[static_cast<std::size_t>(table)].values[static_cast<std::size_t>(index)] =
                data[position + static_cast<std::size_t>(index)];
        }
        quant_tables_[static_cast<std::size_t>(table)].valid = true;
        position += 64;
    }
    return true;
}

bool Decoder::parse_huffman(std::span<const std::uint8_t> data, std::string& error) {
    std::size_t position = 0;
    while (position < data.size()) {
        if (data.size() - position < 17) {
            error = "JPEG: truncated Huffman table";
            return false;
        }
        const std::uint8_t info = data[position++];
        const int table_class = info >> 4;
        const int table = info & 0x0F;
        if (table_class > 1 || table > 3) {
            error = "JPEG: invalid Huffman table selector";
            return false;
        }
        std::size_t symbol_count = 0;
        for (int index = 0; index < 16; ++index) {
            symbol_count += data[position + static_cast<std::size_t>(index)];
        }
        if (data.size() - position - 16 < symbol_count) {
            error = "JPEG: truncated Huffman symbols";
            return false;
        }
        HuffmanTable& target = table_class == 0 ? dc_tables_[static_cast<std::size_t>(table)]
                                                : ac_tables_[static_cast<std::size_t>(table)];
        if (!target.build(data.data() + position, 16 + symbol_count, error)) {
            return false;
        }
        position += 16 + symbol_count;
    }
    return true;
}

bool Decoder::parse_frame(std::span<const std::uint8_t> data, std::string& error) {
    if (have_frame_) {
        error = "JPEG: duplicate frame header";
        return false;
    }
    if (data.size() < 6) {
        error = "JPEG: truncated frame header";
        return false;
    }
    const int precision = data[0];
    const int height = read_be16(data.data() + 1);
    const int width = read_be16(data.data() + 3);
    const int component_count = data[5];
    if (precision != 8) {
        error =
            "JPEG: only 8-bit precision is supported (found " + std::to_string(precision) + "-bit)";
        return false;
    }
    if (component_count == 4) {
        error = "JPEG: four-component (CMYK/YCCK) frames are not supported";
        return false;
    }
    if (component_count != 1 && component_count != 3) {
        error = "JPEG: only one- and three-component frames are supported";
        return false;
    }
    if (data.size() != static_cast<std::size_t>(6 + 3 * component_count)) {
        error = "JPEG: frame header has the wrong length";
        return false;
    }
    if (width == 0) {
        error = "JPEG: image width must be positive";
        return false;
    }
    if (height == 0) {
        error = "JPEG: DNL-defined image height is not supported";
        return false;
    }
    if (width > static_cast<int>(kMaxImageDimension) ||
        height > static_cast<int>(kMaxImageDimension)) {
        error = "JPEG: image dimensions exceed the 16384-pixel limit";
        return false;
    }
    if (static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height) > kMaxImagePixels) {
        error = "JPEG: image exceeds the 64-million-pixel limit";
        return false;
    }

    width_ = static_cast<std::uint16_t>(width);
    height_ = static_cast<std::uint16_t>(height);
    components_.clear();
    components_.resize(static_cast<std::size_t>(component_count));
    horizontal_max_ = 1;
    vertical_max_ = 1;
    for (int index = 0; index < component_count; ++index) {
        const std::size_t base = static_cast<std::size_t>(6 + 3 * index);
        Component& component = components_[static_cast<std::size_t>(index)];
        component.id = data[base];
        component.horizontal = data[base + 1] >> 4;
        component.vertical = data[base + 1] & 0x0F;
        component.quant_table = data[base + 2];
        if (component.horizontal < 1 || component.horizontal > 4 || component.vertical < 1 ||
            component.vertical > 4) {
            error = "JPEG: invalid sampling factors";
            return false;
        }
        if (component.quant_table > 3) {
            error = "JPEG: invalid quantization table selector";
            return false;
        }
        horizontal_max_ = std::max(horizontal_max_, component.horizontal);
        vertical_max_ = std::max(vertical_max_, component.vertical);
    }

    mcu_columns_ = (width + 8 * horizontal_max_ - 1) / (8 * horizontal_max_);
    mcu_rows_ = (height + 8 * vertical_max_ - 1) / (8 * vertical_max_);
    for (Component& component : components_) {
        const int blocks_x = mcu_columns_ * component.horizontal;
        const int blocks_y = mcu_rows_ * component.vertical;
        component.plane_width = blocks_x * 8;
        component.plane_height = blocks_y * 8;
        component.plane.assign(static_cast<std::size_t>(component.plane_width) *
                                   static_cast<std::size_t>(component.plane_height),
                               0);
        component.decoded = false;
    }
    have_frame_ = true;
    return true;
}

bool Decoder::parse_scan(std::span<const std::uint8_t> data, ByteStream& stream,
                         std::string& error) {
    if (!have_frame_) {
        error = "JPEG: scan appears before the frame header";
        return false;
    }
    if (data.size() < 1) {
        error = "JPEG: truncated scan header";
        return false;
    }
    const int scan_component_count = data[0];
    if (scan_component_count < 1 || scan_component_count > 4) {
        error = "JPEG: invalid scan component count";
        return false;
    }
    if (data.size() != static_cast<std::size_t>(1 + 2 * scan_component_count + 3)) {
        error = "JPEG: scan header has the wrong length";
        return false;
    }

    std::array<int, 4> scan_components{};
    std::array<int, 4> dc_tables{};
    std::array<int, 4> ac_tables{};
    for (int index = 0; index < scan_component_count; ++index) {
        const std::uint8_t id = data[static_cast<std::size_t>(1 + 2 * index)];
        const std::uint8_t selectors = data[static_cast<std::size_t>(2 + 2 * index)];
        const int dc = selectors >> 4;
        const int ac = selectors & 0x0F;
        if (dc > 3 || ac > 3) {
            error = "JPEG: invalid Huffman table selector in scan";
            return false;
        }
        int component_index = -1;
        for (std::size_t candidate = 0; candidate < components_.size(); ++candidate) {
            if (components_[candidate].id == id) {
                component_index = static_cast<int>(candidate);
                break;
            }
        }
        if (component_index < 0) {
            error = "JPEG: scan names an unknown component";
            return false;
        }
        if (!dc_tables_[static_cast<std::size_t>(dc)].valid ||
            !ac_tables_[static_cast<std::size_t>(ac)].valid) {
            error = "JPEG: scan refers to a missing Huffman table";
            return false;
        }
        if (!quant_tables_[static_cast<std::size_t>(
                               components_[static_cast<std::size_t>(component_index)].quant_table)]
                 .valid) {
            error = "JPEG: component refers to a missing quantization table";
            return false;
        }
        for (int previous = 0; previous < index; ++previous) {
            if (scan_components[static_cast<std::size_t>(previous)] == component_index) {
                error = "JPEG: scan lists a component twice";
                return false;
            }
        }
        scan_components[static_cast<std::size_t>(index)] = component_index;
        dc_tables[static_cast<std::size_t>(index)] = dc;
        ac_tables[static_cast<std::size_t>(index)] = ac;
    }

    const std::uint8_t spectral_start =
        data[static_cast<std::size_t>(1 + 2 * scan_component_count)];
    const std::uint8_t spectral_end = data[static_cast<std::size_t>(2 + 2 * scan_component_count)];
    const std::uint8_t approximation = data[static_cast<std::size_t>(3 + 2 * scan_component_count)];
    if (spectral_start != 0 || spectral_end != 63 || approximation != 0) {
        error = "JPEG: only baseline sequential scans are supported";
        return false;
    }

    for (int index = 0; index < scan_component_count; ++index) {
        Component& component =
            components_[static_cast<std::size_t>(scan_components[static_cast<std::size_t>(index)])];
        component.dc_table = dc_tables[static_cast<std::size_t>(index)];
        component.ac_table = ac_tables[static_cast<std::size_t>(index)];
        component.dc_predictor = 0;
    }

    return decode_scan(stream, scan_component_count, scan_components, error);
}

bool Decoder::decode_scan(ByteStream& stream, int scan_component_count,
                          const std::array<int, 4>& scan_components, std::string& error) {
    EntropyReader reader(stream);
    int total_mcus = 0;
    bool interleaved = scan_component_count > 1;
    if (interleaved) {
        total_mcus = mcu_columns_ * mcu_rows_;
    } else {
        const Component& component = components_[static_cast<std::size_t>(scan_components[0])];
        if (!quant_tables_[static_cast<std::size_t>(component.quant_table)].valid) {
            error = "JPEG: component refers to a missing quantization table";
            return false;
        }
        total_mcus = (component.plane_width / 8) * (component.plane_height / 8);
    }

    int restart_index = 0;
    for (int mcu = 0; mcu < total_mcus; ++mcu) {
        if (restart_interval_ > 0 && mcu > 0 && mcu % restart_interval_ == 0) {
            if (!reader.consume_restart(restart_index, error)) {
                return false;
            }
            restart_index = (restart_index + 1) % 8;
            for (int index = 0; index < scan_component_count; ++index) {
                components_[static_cast<std::size_t>(
                                scan_components[static_cast<std::size_t>(index)])]
                    .dc_predictor = 0;
            }
        }

        if (interleaved) {
            const int mcu_x = mcu % mcu_columns_;
            const int mcu_y = mcu / mcu_columns_;
            for (int index = 0; index < scan_component_count; ++index) {
                const int component_index = scan_components[static_cast<std::size_t>(index)];
                const Component& component = components_[static_cast<std::size_t>(component_index)];
                for (int vertical = 0; vertical < component.vertical; ++vertical) {
                    for (int horizontal = 0; horizontal < component.horizontal; ++horizontal) {
                        const int block_x = mcu_x * component.horizontal + horizontal;
                        const int block_y = mcu_y * component.vertical + vertical;
                        if (!decode_block(reader, component_index, block_x, block_y, error)) {
                            return false;
                        }
                    }
                }
            }
        } else {
            const int component_index = scan_components[0];
            const Component& component = components_[static_cast<std::size_t>(component_index)];
            const int blocks_x = component.plane_width / 8;
            const int block_x = mcu % blocks_x;
            const int block_y = mcu / blocks_x;
            if (!decode_block(reader, component_index, block_x, block_y, error)) {
                return false;
            }
        }
    }

    reader.align();
    for (int index = 0; index < scan_component_count; ++index) {
        components_[static_cast<std::size_t>(scan_components[static_cast<std::size_t>(index)])]
            .decoded = true;
    }
    return true;
}

bool Decoder::decode_block(EntropyReader& reader, int component_index, int block_x, int block_y,
                           std::string& error) {
    Component& component = components_[static_cast<std::size_t>(component_index)];
    const QuantTable& quant = quant_tables_[static_cast<std::size_t>(component.quant_table)];
    const HuffmanTable& dc = dc_tables_[static_cast<std::size_t>(component.dc_table)];
    const HuffmanTable& ac = ac_tables_[static_cast<std::size_t>(component.ac_table)];

    int dc_size = 0;
    if (!dc.decode(reader, dc_size) || dc_size < 0 || dc_size > 11) {
        error = "JPEG: invalid DC coefficient";
        return false;
    }
    int dc_bits = 0;
    if (!reader.read_bits(dc_size, dc_bits)) {
        error = "JPEG: truncated DC coefficient";
        return false;
    }
    component.dc_predictor += extend(dc_bits, dc_size);

    std::array<int, 64> coefficients{};
    coefficients[0] = component.dc_predictor;
    int zigzag = 1;
    while (zigzag < 64) {
        int symbol = 0;
        if (!ac.decode(reader, symbol)) {
            error = "JPEG: truncated AC coefficient";
            return false;
        }
        if (symbol == 0x00) {
            break;
        }
        const int run = symbol >> 4;
        const int size = symbol & 0x0F;
        if (size == 0) {
            if (run != 15) {
                error = "JPEG: invalid zero-run AC symbol";
                return false;
            }
            zigzag += 16;
            continue;
        }
        zigzag += run;
        if (zigzag >= 64) {
            error = "JPEG: AC coefficient runs past the block";
            return false;
        }
        int bits = 0;
        if (!reader.read_bits(size, bits)) {
            error = "JPEG: truncated AC coefficient";
            return false;
        }
        coefficients[static_cast<std::size_t>(zigzag)] = extend(bits, size);
        ++zigzag;
    }

    std::array<int, 64> natural{};
    for (std::size_t index = 0; index < 64; ++index) {
        natural[static_cast<std::size_t>(kZigZag[index])] =
            coefficients[index] * quant.values[index];
    }
    inverse_dct(natural,
                component.plane.data() +
                    static_cast<std::size_t>(block_y) * 8 *
                        static_cast<std::size_t>(component.plane_width) +
                    static_cast<std::size_t>(block_x) * 8,
                component.plane_width);
    return true;
}

bool Decoder::write_rgba(Image& image, std::string& error) const {
    if (!have_frame_ || components_.empty()) {
        error = "JPEG: no frame was decoded";
        return false;
    }
    for (const Component& component : components_) {
        if (!component.decoded) {
            error = "JPEG: not every component was decoded";
            return false;
        }
    }

    image.width = width_;
    image.height = height_;
    image.pixels.resize(static_cast<std::size_t>(width_) * height_ * 4);

    const auto sample = [](const Component& component, int x, int y) -> int {
        const int plane_x = std::clamp(x, 0, component.plane_width - 1);
        const int plane_y = std::clamp(y, 0, component.plane_height - 1);
        return component.plane[static_cast<std::size_t>(plane_y) *
                                   static_cast<std::size_t>(component.plane_width) +
                               static_cast<std::size_t>(plane_x)];
    };

    for (int y = 0; y < height_; ++y) {
        for (int x = 0; x < width_; ++x) {
            std::uint8_t red = 0;
            std::uint8_t green = 0;
            std::uint8_t blue = 0;
            if (components_.size() == 1) {
                red = green = blue = static_cast<std::uint8_t>(sample(components_[0], x, y));
            } else {
                const Component& luminance = components_[0];
                const Component& blue_chroma = components_[1];
                const Component& red_chroma = components_[2];
                const int luma = sample(luminance, x * luminance.horizontal / horizontal_max_,
                                        y * luminance.vertical / vertical_max_);
                const int cb = sample(blue_chroma, x * blue_chroma.horizontal / horizontal_max_,
                                      y * blue_chroma.vertical / vertical_max_) -
                               128;
                const int cr = sample(red_chroma, x * red_chroma.horizontal / horizontal_max_,
                                      y * red_chroma.vertical / vertical_max_) -
                               128;
                const long r = std::lround(luma + 1.402 * cr);
                const long g = std::lround(luma - 0.344136 * cb - 0.714136 * cr);
                const long b = std::lround(luma + 1.772 * cb);
                red = static_cast<std::uint8_t>(std::clamp(r, 0L, 255L));
                green = static_cast<std::uint8_t>(std::clamp(g, 0L, 255L));
                blue = static_cast<std::uint8_t>(std::clamp(b, 0L, 255L));
            }
            const std::size_t index = (static_cast<std::size_t>(y) * width_ + x) * 4;
            image.pixels[index] = red;
            image.pixels[index + 1] = green;
            image.pixels[index + 2] = blue;
            image.pixels[index + 3] = 255;
        }
    }
    return true;
}

bool Decoder::decode(std::span<const std::uint8_t> bytes, Image& image, std::string& error) {
    ByteStream stream{bytes};
    std::uint16_t signature = 0;
    if (!stream.read_u16(signature) || signature != 0xFFD8) {
        error = "JPEG: missing SOI marker";
        return false;
    }

    while (!have_eoi_) {
        std::uint8_t marker = 0;
        if (!read_marker(stream, marker, error)) {
            return false;
        }
        if (marker == 0xD9) {
            have_eoi_ = true;
            break;
        }
        if (marker == 0xD8) {
            error = "JPEG: duplicate SOI marker";
            return false;
        }
        if (marker >= 0xD0 && marker <= 0xD7) {
            error = "JPEG: unexpected restart marker outside a scan";
            return false;
        }
        if (marker == 0x01) {
            continue;
        }

        std::span<const std::uint8_t> data;
        if (!read_segment(stream, data, error)) {
            return false;
        }

        switch (marker) {
            case 0xDB:
                if (!parse_quantisation(data, error)) {
                    return false;
                }
                break;
            case 0xC4:
                if (!parse_huffman(data, error)) {
                    return false;
                }
                break;
            case 0xC0:
                if (!parse_frame(data, error)) {
                    return false;
                }
                break;
            case 0xC1:
                error = "JPEG: extended sequential (SOF1) frames are not supported";
                return false;
            case 0xC2:
                error = "JPEG: progressive (SOF2) frames are not supported";
                return false;
            case 0xC3:
                error = "JPEG: lossless (SOF3) frames are not supported";
                return false;
            case 0xC5:
            case 0xC6:
            case 0xC7:
            case 0xCD:
            case 0xCE:
            case 0xCF:
                error = "JPEG: differential frames are not supported";
                return false;
            case 0xC9:
            case 0xCA:
            case 0xCB:
                error = "JPEG: arithmetic-coded frames are not supported";
                return false;
            case 0xCC:
                error = "JPEG: arithmetic coding is not supported";
                return false;
            case 0xDA:
                if (!parse_scan(data, stream, error)) {
                    return false;
                }
                break;
            case 0xDD:
                if (data.size() != 2) {
                    error = "JPEG: invalid restart interval segment";
                    return false;
                }
                restart_interval_ = read_be16(data.data());
                break;
            case 0xDC:
                error = "JPEG: DNL-defined image height is not supported";
                return false;
            case 0xE0:
            case 0xE1:
            case 0xE2:
            case 0xE3:
            case 0xE4:
            case 0xE5:
            case 0xE6:
            case 0xE7:
            case 0xE8:
            case 0xE9:
            case 0xEA:
            case 0xEB:
            case 0xEC:
            case 0xED:
            case 0xEE:
            case 0xEF:
            case 0xFE:
                break;
            default:
                error = "JPEG: unsupported marker 0x" + std::to_string(static_cast<int>(marker));
                return false;
        }
    }

    return write_rgba(image, error);
}

}  // namespace

bool decode_jpeg(std::span<const std::uint8_t> bytes, Image& image, std::string& error) {
    error.clear();
    image = Image{};
    Decoder decoder;
    return decoder.decode(bytes, image, error);
}

bool decode_image(std::span<const std::uint8_t> bytes, std::string_view mime_type, Image& image,
                  std::string& error) {
    error.clear();
    image = Image{};
    const bool png = bytes.size() >= 8 && bytes[0] == 0x89 && bytes[1] == 0x50 &&
                     bytes[2] == 0x4E && bytes[3] == 0x47;
    const bool jpeg = bytes.size() >= 3 && bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[2] == 0xFF;
    if (png) {
        if (!mime_type.empty() && mime_type != "image/png") {
            error = "image bytes are PNG but the declared MIME type is '" + std::string(mime_type) +
                    "'";
            return false;
        }
        return decode_png(bytes, image, error);
    }
    if (jpeg) {
        if (!mime_type.empty() && mime_type != "image/jpeg") {
            error = "image bytes are JPEG but the declared MIME type is '" +
                    std::string(mime_type) + "'";
            return false;
        }
        return decode_jpeg(bytes, image, error);
    }
    error = "unsupported image format (only PNG and JPEG are accepted)";
    return false;
}

}  // namespace aurora::asset
