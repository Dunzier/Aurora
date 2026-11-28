#include "inflate.hpp"

#include <array>

namespace aurora::asset {
namespace {

constexpr int kMaxBits = 15;
constexpr int kMaxSymbols = 288;
constexpr int kWindowSize = 32768;

class BitReader {
public:
    BitReader(std::span<const std::uint8_t> input) : input_(input) {}

    [[nodiscard]] bool read_bits(int count, std::uint32_t& value) {
        value = 0;
        for (int index = 0; index < count; ++index) {
            std::uint32_t bit = 0;
            if (!read_bit(bit)) {
                return false;
            }
            value |= bit << index;
        }
        return true;
    }

    [[nodiscard]] bool read_bit(std::uint32_t& bit) {
        if (bit_position_ == 0) {
            if (position_ >= input_.size()) {
                return false;
            }
            byte_ = input_[position_++];
        }
        bit = (byte_ >> bit_position_) & 1U;
        bit_position_ = (bit_position_ + 1) % 8;
        return true;
    }

    // Discards the remaining bits in the current byte.
    void align_to_byte() noexcept {
        bit_position_ = 0;
    }

    [[nodiscard]] bool read_byte(std::uint8_t& byte) {
        align_to_byte();
        if (position_ >= input_.size()) {
            return false;
        }
        byte = input_[position_++];
        return true;
    }

    [[nodiscard]] bool read_u16(std::uint16_t& value) {
        std::uint8_t low = 0;
        std::uint8_t high = 0;
        if (!read_byte(low) || !read_byte(high)) {
            return false;
        }
        value = static_cast<std::uint16_t>(low | (static_cast<std::uint16_t>(high) << 8U));
        return true;
    }

private:
    std::span<const std::uint8_t> input_;
    std::size_t position_ = 0;
    std::uint8_t byte_ = 0;
    int bit_position_ = 0;
};

// Canonical Huffman decoding table. Canonical codes of one length are
// consecutive integers, so a table of first-code and first-symbol offsets per
// length is enough: read bits until the accumulated code falls inside the
// range for its length, then index the symbol list.
class Huffman {
public:
    void reset() {
        counts_.fill(0);
        first_code_.fill(0);
        first_symbol_.fill(0);
        symbols_.clear();
    }

    [[nodiscard]] bool build(const std::vector<std::uint8_t>& lengths, std::string& error) {
        reset();
        for (std::uint8_t length : lengths) {
            if (length > kMaxBits) {
                error = "DEFLATE: Huffman code length exceeds 15 bits";
                return false;
            }
            if (length > 0) {
                ++counts_[length];
            }
        }

        int remaining = 1;
        for (int length = 1; length <= kMaxBits; ++length) {
            remaining <<= 1;
            remaining -= counts_[length];
            if (remaining < 0) {
                error = "DEFLATE: over-subscribed Huffman code";
                return false;
            }
        }

        int code = 0;
        int symbol_index = 0;
        for (int length = 1; length <= kMaxBits; ++length) {
            first_code_[length] = code;
            first_symbol_[length] = symbol_index;
            symbol_index += counts_[length];
            code = (code + counts_[length]) << 1;
        }

        symbols_.resize(static_cast<std::size_t>(symbol_index));
        std::array<int, kMaxBits + 1> next = first_symbol_;
        for (std::size_t symbol = 0; symbol < lengths.size(); ++symbol) {
            const int length = lengths[symbol];
            if (length != 0) {
                symbols_[static_cast<std::size_t>(next[length]++)] = static_cast<int>(symbol);
            }
        }
        return true;
    }

    [[nodiscard]] bool decode(BitReader& reader, int& symbol) const {
        int code = 0;
        for (int length = 1; length <= kMaxBits; ++length) {
            std::uint32_t bit = 0;
            if (!reader.read_bit(bit)) {
                return false;
            }
            code = (code << 1) | static_cast<int>(bit);
            const int first = first_code_[length];
            if (code >= first && code < first + counts_[length]) {
                const auto position =
                    static_cast<std::size_t>(first_symbol_[length] + code - first);
                if (position >= symbols_.size()) {
                    return false;
                }
                symbol = symbols_[position];
                return true;
            }
        }
        return false;
    }

private:
    std::array<int, kMaxBits + 1> counts_{};
    std::array<int, kMaxBits + 1> first_code_{};
    std::array<int, kMaxBits + 1> first_symbol_{};
    std::vector<int> symbols_;
};

constexpr std::array<int, 29> kLengthBase = {3,  4,  5,  6,   7,   8,   9,   10,  11, 13,
                                             15, 17, 19, 23,  27,  31,  35,  43,  51, 59,
                                             67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr std::array<int, 29> kLengthExtra = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                              2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr std::array<int, 30> kDistanceBase = {
    1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
    193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr std::array<int, 30> kDistanceExtra = {0, 0, 0,  0,  1,  1,  2,  2,  3,  3,
                                                4, 4, 5,  5,  6,  6,  7,  7,  8,  8,
                                                9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

constexpr std::array<int, 19> kCodeLengthOrder = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                                  11, 4,  12, 3, 13, 2, 14, 1, 15};

std::uint32_t adler32(std::span<const std::uint8_t> data) noexcept {
    constexpr std::uint32_t kModulus = 65521;
    std::uint32_t a = 1;
    std::uint32_t b = 0;
    for (std::uint8_t byte : data) {
        a = (a + byte) % kModulus;
        b = (b + a) % kModulus;
    }
    return (b << 16U) | a;
}

bool append_byte(std::vector<std::uint8_t>& output, std::size_t max_output, std::uint8_t byte) {
    if (output.size() >= max_output) {
        return false;
    }
    output.push_back(byte);
    return true;
}

bool build_fixed_tables(Huffman& literal, Huffman& distance, std::string& error) {
    std::vector<std::uint8_t> literal_lengths(288);
    for (std::size_t symbol = 0; symbol < literal_lengths.size(); ++symbol) {
        if (symbol <= 143) {
            literal_lengths[symbol] = 8;
        } else if (symbol <= 255) {
            literal_lengths[symbol] = 9;
        } else if (symbol <= 279) {
            literal_lengths[symbol] = 7;
        } else {
            literal_lengths[symbol] = 8;
        }
    }
    if (!literal.build(literal_lengths, error)) {
        return false;
    }
    const std::vector<std::uint8_t> distance_lengths(32, 5);
    return distance.build(distance_lengths, error);
}

bool build_dynamic_tables(BitReader& reader, Huffman& literal, Huffman& distance,
                          std::string& error) {
    std::uint32_t literal_count = 0;
    std::uint32_t distance_count = 0;
    std::uint32_t code_length_count = 0;
    if (!reader.read_bits(5, literal_count) || !reader.read_bits(5, distance_count) ||
        !reader.read_bits(4, code_length_count)) {
        error = "DEFLATE: truncated dynamic block header";
        return false;
    }
    literal_count += 257;
    distance_count += 1;
    code_length_count += 4;
    if (literal_count > 286 || distance_count > 32) {
        error = "DEFLATE: dynamic block declares too many symbols";
        return false;
    }

    std::vector<std::uint8_t> code_lengths(19, 0);
    for (std::uint32_t index = 0; index < code_length_count; ++index) {
        std::uint32_t length = 0;
        if (!reader.read_bits(3, length)) {
            error = "DEFLATE: truncated code-length table";
            return false;
        }
        code_lengths[static_cast<std::size_t>(kCodeLengthOrder[index])] =
            static_cast<std::uint8_t>(length);
    }
    Huffman code_length_table;
    if (!code_length_table.build(code_lengths, error)) {
        return false;
    }

    std::vector<std::uint8_t> lengths;
    lengths.reserve(static_cast<std::size_t>(literal_count + distance_count));
    while (lengths.size() < literal_count + distance_count) {
        int symbol = 0;
        if (!code_length_table.decode(reader, symbol)) {
            error = "DEFLATE: truncated code lengths";
            return false;
        }
        if (symbol < 16) {
            lengths.push_back(static_cast<std::uint8_t>(symbol));
        } else if (symbol == 16) {
            if (lengths.empty()) {
                error = "DEFLATE: repeat code has no previous length";
                return false;
            }
            std::uint32_t repeat = 0;
            if (!reader.read_bits(2, repeat)) {
                error = "DEFLATE: truncated repeat code";
                return false;
            }
            repeat += 3;
            if (lengths.size() + repeat > literal_count + distance_count) {
                error = "DEFLATE: repeat runs past the code-length table";
                return false;
            }
            lengths.insert(lengths.end(), repeat, lengths.back());
        } else {
            std::uint32_t extra = 0;
            std::uint32_t repeat = 0;
            if (symbol == 17) {
                if (!reader.read_bits(3, extra)) {
                    error = "DEFLATE: truncated zero repeat";
                    return false;
                }
                repeat = 3 + extra;
            } else {
                if (!reader.read_bits(7, extra)) {
                    error = "DEFLATE: truncated zero repeat";
                    return false;
                }
                repeat = 11 + extra;
            }
            if (lengths.size() + repeat > literal_count + distance_count) {
                error = "DEFLATE: zero repeat runs past the code-length table";
                return false;
            }
            lengths.insert(lengths.end(), repeat, 0);
        }
    }

    std::vector<std::uint8_t> literal_lengths(lengths.begin(), lengths.begin() + literal_count);
    std::vector<std::uint8_t> distance_lengths(lengths.begin() + literal_count, lengths.end());
    if (!literal.build(literal_lengths, error)) {
        return false;
    }
    return distance.build(distance_lengths, error);
}

bool inflate_block_body(BitReader& reader, const Huffman& literal, const Huffman& distance,
                        std::vector<std::uint8_t>& output, std::size_t max_output,
                        std::string& error) {
    while (true) {
        int symbol = 0;
        if (!literal.decode(reader, symbol)) {
            error = "DEFLATE: truncated Huffman-coded data";
            return false;
        }
        if (symbol < 256) {
            if (!append_byte(output, max_output, static_cast<std::uint8_t>(symbol))) {
                error = "DEFLATE: decompressed data is larger than expected";
                return false;
            }
            continue;
        }
        if (symbol == 256) {
            return true;
        }
        const int length_index = symbol - 257;
        if (length_index < 0 || length_index >= static_cast<int>(kLengthBase.size())) {
            error = "DEFLATE: invalid length symbol";
            return false;
        }
        std::uint32_t extra = 0;
        if (!reader.read_bits(kLengthExtra[static_cast<std::size_t>(length_index)], extra)) {
            error = "DEFLATE: truncated length code";
            return false;
        }
        const std::size_t length =
            static_cast<std::size_t>(kLengthBase[static_cast<std::size_t>(length_index)]) + extra;

        int distance_symbol = 0;
        if (!distance.decode(reader, distance_symbol) || distance_symbol < 0 ||
            distance_symbol >= static_cast<int>(kDistanceBase.size())) {
            error = "DEFLATE: invalid distance symbol";
            return false;
        }
        if (!reader.read_bits(kDistanceExtra[static_cast<std::size_t>(distance_symbol)], extra)) {
            error = "DEFLATE: truncated distance code";
            return false;
        }
        const std::size_t distance_value =
            static_cast<std::size_t>(kDistanceBase[static_cast<std::size_t>(distance_symbol)]) +
            extra;
        if (distance_value == 0 || distance_value > output.size()) {
            error = "DEFLATE: distance reaches before the start of the output";
            return false;
        }
        if (output.size() + length > max_output) {
            error = "DEFLATE: decompressed data is larger than expected";
            return false;
        }
        for (std::size_t index = 0; index < length; ++index) {
            output.push_back(output[output.size() - distance_value]);
        }
    }
}

}  // namespace

bool inflate_zlib(std::span<const std::uint8_t> input, std::size_t max_output,
                  std::vector<std::uint8_t>& output, std::string& error) {
    error.clear();
    output.clear();
    if (input.size() < 2) {
        error = "zlib: stream is too short";
        return false;
    }
    const std::uint8_t cmf = input[0];
    const std::uint8_t flg = input[1];
    if ((cmf & 0x0FU) != 8) {
        error = "zlib: compression method is not DEFLATE";
        return false;
    }
    if ((cmf >> 4U) > 7U) {
        error = "zlib: window size is larger than 32 KiB";
        return false;
    }
    if (((static_cast<std::uint32_t>(cmf) << 8U) | flg) % 31U != 0) {
        error = "zlib: header check bits do not match";
        return false;
    }
    if ((flg & 0x20U) != 0) {
        error = "zlib: preset dictionaries are not supported";
        return false;
    }

    BitReader reader(input.subspan(2));
    bool final_block = false;
    while (!final_block) {
        std::uint32_t final_bit = 0;
        std::uint32_t type = 0;
        if (!reader.read_bit(final_bit) || !reader.read_bits(2, type)) {
            error = "DEFLATE: truncated block header";
            return false;
        }
        final_block = final_bit != 0;
        if (type == 0) {
            reader.align_to_byte();
            std::uint16_t length = 0;
            std::uint16_t complement = 0;
            if (!reader.read_u16(length) || !reader.read_u16(complement)) {
                error = "DEFLATE: truncated stored block header";
                return false;
            }
            if (static_cast<std::uint16_t>(~length) != complement) {
                error = "DEFLATE: stored block length check failed";
                return false;
            }
            if (output.size() + length > max_output) {
                error = "DEFLATE: decompressed data is larger than expected";
                return false;
            }
            for (std::uint16_t index = 0; index < length; ++index) {
                std::uint8_t byte = 0;
                if (!reader.read_byte(byte)) {
                    error = "DEFLATE: truncated stored block";
                    return false;
                }
                output.push_back(byte);
            }
            continue;
        }

        Huffman literal;
        Huffman distance;
        if (type == 1) {
            if (!build_fixed_tables(literal, distance, error)) {
                return false;
            }
        } else if (type == 2) {
            if (!build_dynamic_tables(reader, literal, distance, error)) {
                return false;
            }
        } else {
            error = "DEFLATE: reserved block type";
            return false;
        }
        if (!inflate_block_body(reader, literal, distance, output, max_output, error)) {
            return false;
        }
    }

    reader.align_to_byte();
    std::uint8_t adler_bytes[4] = {};
    for (std::uint8_t& byte : adler_bytes) {
        if (!reader.read_byte(byte)) {
            error = "zlib: missing Adler-32 checksum";
            return false;
        }
    }
    const std::uint32_t expected = (static_cast<std::uint32_t>(adler_bytes[0]) << 24U) |
                                   (static_cast<std::uint32_t>(adler_bytes[1]) << 16U) |
                                   (static_cast<std::uint32_t>(adler_bytes[2]) << 8U) |
                                   adler_bytes[3];
    if (adler32(output) != expected) {
        error = "zlib: Adler-32 checksum does not match";
        return false;
    }
    return true;
}

}  // namespace aurora::asset
