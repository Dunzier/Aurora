#pragma once

#include <cstdint>
#include <cstring>

namespace aurora::detail {

// IEEE binary32 to binary16 with round-to-nearest-even. Environment radiance
// beyond the half-float range saturates to the largest finite half rather than
// to infinity: a captured sun can exceed what the 16-bit float maps hold, and
// an infinity in those maps poisons every shading sum that samples them.
inline std::uint16_t float_to_half(float value) noexcept {
    constexpr std::uint16_t kMaxFiniteHalf = 0x7BFFU;
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const std::uint32_t sign = (bits >> 16U) & 0x8000U;
    const std::uint32_t exponent = (bits >> 23U) & 0xFFU;
    const std::uint32_t mantissa = bits & 0x7FFFFFU;
    if (exponent == 0xFFU) {
        const std::uint16_t payload = mantissa != 0 ? 0x200U : 0U;
        return static_cast<std::uint16_t>(sign | 0x7C00U | payload);
    }
    const int half_exponent = static_cast<int>(exponent) - 127 + 15;
    if (half_exponent >= 0x1F) {
        return static_cast<std::uint16_t>(sign | kMaxFiniteHalf);
    }
    if (half_exponent <= 0) {
        if (half_exponent < -10) {
            return static_cast<std::uint16_t>(sign);
        }
        const std::uint32_t normalized = mantissa | 0x800000U;
        const int shift = 14 - half_exponent;
        std::uint32_t rounded = normalized >> shift;
        const std::uint32_t remainder = normalized & ((1U << shift) - 1U);
        const std::uint32_t halfway = 1U << (shift - 1);
        if (remainder > halfway || (remainder == halfway && (rounded & 1U) != 0)) {
            ++rounded;
        }
        return static_cast<std::uint16_t>(sign | rounded);
    }
    std::uint32_t result =
        sign | (static_cast<std::uint32_t>(half_exponent) << 10U) | (mantissa >> 13U);
    const std::uint32_t remainder = mantissa & 0x1FFFU;
    if (remainder > 0x1000U || (remainder == 0x1000U && (result & 1U) != 0)) {
        ++result;
    }
    // Rounding the largest finite exponent up would overflow to infinity.
    if ((result & 0x7FFFU) >= 0x7C00U) {
        result = sign | kMaxFiniteHalf;
    }
    return static_cast<std::uint16_t>(result);
}

}  // namespace aurora::detail
