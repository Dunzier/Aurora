#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace aurora::asset {

// Decompresses a zlib stream (RFC 1950) whose payload is DEFLATE (RFC 1951)
// and verifies its Adler-32 checksum. Supports stored, fixed-Huffman, and
// dynamic-Huffman blocks. Output larger than `max_output` is rejected before
// it is allocated, so an adversarial stream cannot exhaust memory.
[[nodiscard]] bool inflate_zlib(std::span<const std::uint8_t> input, std::size_t max_output,
                                std::vector<std::uint8_t>& output, std::string& error);

}  // namespace aurora::asset
