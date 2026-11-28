#pragma once

#include <aurora/math.hpp>

#include <cstddef>
#include <sstream>

#include "harness.hpp"

// Approximate comparisons and shared constants for the math tests. The public
// math API exposes components and matrix columns directly, so these helpers
// stay on the public surface; they only add tolerance handling and readable
// failure output.
namespace aurora::test {

inline constexpr float k_math_tolerance = 1e-5f;
inline constexpr float k_half_pi = 1.57079632679489661923f;

inline void check_vec3_near(const char* file, int line, const char* expression, const Vec3& actual,
                            const Vec3& expected, float tolerance) {
    if (near(actual.x, expected.x, tolerance) && near(actual.y, expected.y, tolerance) &&
        near(actual.z, expected.z, tolerance)) {
        return;
    }

    std::ostringstream detail;
    detail << expression << '\n'
           << "  actual:    (" << actual.x << ", " << actual.y << ", " << actual.z << ")\n"
           << "  expected:  (" << expected.x << ", " << expected.y << ", " << expected.z << ")\n"
           << "  tolerance: " << tolerance;
    report_failure(file, line, detail.str());
}

// Shared by Vec4 and Quat, which both expose x, y, z, and w.
template <typename Value>
void check_xyzw_near(const char* file, int line, const char* expression, const Value& actual,
                     const Value& expected, float tolerance) {
    if (near(actual.x, expected.x, tolerance) && near(actual.y, expected.y, tolerance) &&
        near(actual.z, expected.z, tolerance) && near(actual.w, expected.w, tolerance)) {
        return;
    }

    std::ostringstream detail;
    detail << expression << '\n'
           << "  actual:    (" << actual.x << ", " << actual.y << ", " << actual.z << ", "
           << actual.w << ")\n"
           << "  expected:  (" << expected.x << ", " << expected.y << ", " << expected.z << ", "
           << expected.w << ")\n"
           << "  tolerance: " << tolerance;
    report_failure(file, line, detail.str());
}

inline void check_mat4_near(const char* file, int line, const char* expression, const Mat4& actual,
                            const Mat4& expected, float tolerance) {
    for (std::size_t column = 0; column < actual.columns.size(); ++column) {
        for (std::size_t row = 0; row < 4; ++row) {
            const float actual_value = actual[column][row];
            const float expected_value = expected[column][row];
            if (!near(actual_value, expected_value, tolerance)) {
                std::ostringstream detail;
                detail << expression << '\n'
                       << "  actual[" << column << "][" << row << "]:   " << actual_value << '\n'
                       << "  expected[" << column << "][" << row << "]: " << expected_value << '\n'
                       << "  tolerance: " << tolerance;
                report_failure(file, line, detail.str());
                return;
            }
        }
    }
}

}  // namespace aurora::test

#define CHECK_VEC3_NEAR(actual, expected, tolerance)                                               \
    ::aurora::test::check_vec3_near(__FILE__, __LINE__, #actual " ~= " #expected, (actual),        \
                                    (expected), (tolerance))

#define CHECK_VEC4_NEAR(actual, expected, tolerance)                                               \
    ::aurora::test::check_xyzw_near(__FILE__, __LINE__, #actual " ~= " #expected, (actual),        \
                                    (expected), (tolerance))

#define CHECK_MAT4_NEAR(actual, expected, tolerance)                                               \
    ::aurora::test::check_mat4_near(__FILE__, __LINE__, #actual " ~= " #expected, (actual),        \
                                    (expected), (tolerance))

#define CHECK_QUAT_NEAR(actual, expected, tolerance)                                               \
    ::aurora::test::check_xyzw_near(__FILE__, __LINE__, #actual " ~= " #expected, (actual),        \
                                    (expected), (tolerance))
