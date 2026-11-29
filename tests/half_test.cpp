#include "half.hpp"

#include <cstdint>
#include <limits>

#include "harness.hpp"

namespace {

constexpr std::uint16_t kMaxFiniteHalf = 0x7BFF;
constexpr std::uint16_t kPositiveInfinity = 0x7C00;

std::uint16_t half_of(float value) {
    return aurora::detail::float_to_half(value);
}

}  // namespace

AURORA_TEST(half_converts_representable_values) {
    CHECK_EQ(half_of(0.0f), std::uint16_t{0x0000});
    CHECK_EQ(half_of(1.0f), std::uint16_t{0x3C00});
    CHECK_EQ(half_of(-1.0f), std::uint16_t{0xBC00});
    CHECK_EQ(half_of(65504.0f), kMaxFiniteHalf);
    CHECK_EQ(half_of(-65504.0f), std::uint16_t{0xFBFF});
    CHECK_EQ(half_of(1.0e-9f), std::uint16_t{0x0000});
}

AURORA_TEST(half_saturates_radiance_beyond_the_largest_finite_value) {
    // A captured sun can exceed the half-float range; saturating keeps the
    // prepared environment maps finite instead of poisoning them with
    // infinity.
    CHECK_EQ(half_of(73216.0f), kMaxFiniteHalf);
    CHECK_EQ(half_of(1.0e9f), kMaxFiniteHalf);
    CHECK_EQ(half_of(-1.0e9f), std::uint16_t{0xFBFF});
    // Mantissa rounding must not carry the largest finite exponent into
    // infinity either.
    CHECK_EQ(half_of(65520.0f), kMaxFiniteHalf);
}

AURORA_TEST(half_preserves_infinities_and_marks_nan) {
    CHECK_EQ(half_of(std::numeric_limits<float>::infinity()), kPositiveInfinity);
    CHECK_EQ(half_of(-std::numeric_limits<float>::infinity()), std::uint16_t{0xFC00});
    const std::uint16_t nan = half_of(std::numeric_limits<float>::quiet_NaN());
    CHECK_EQ(nan & 0x7C00U, 0x7C00U);
    CHECK((nan & 0x03FFU) != 0U);
}
