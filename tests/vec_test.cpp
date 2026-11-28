#include <aurora/math.hpp>

#include "harness.hpp"
#include "math_test_utils.hpp"

AURORA_TEST(vec_types_default_to_zero) {
    const aurora::Vec2 v2;
    CHECK_EQ(v2.x, 0.0f);
    CHECK_EQ(v2.y, 0.0f);

    const aurora::Vec3 v3;
    CHECK_EQ(v3.x, 0.0f);
    CHECK_EQ(v3.y, 0.0f);
    CHECK_EQ(v3.z, 0.0f);

    const aurora::Vec4 v4;
    CHECK_EQ(v4.x, 0.0f);
    CHECK_EQ(v4.y, 0.0f);
    CHECK_EQ(v4.z, 0.0f);
    CHECK_EQ(v4.w, 0.0f);
}

AURORA_TEST(vec_construction_exposes_components) {
    const aurora::Vec2 v2{1.0f, 2.0f};
    CHECK_EQ(v2.x, 1.0f);
    CHECK_EQ(v2.y, 2.0f);

    const aurora::Vec3 v3{1.0f, 2.0f, 3.0f};
    CHECK_EQ(v3.x, 1.0f);
    CHECK_EQ(v3.y, 2.0f);
    CHECK_EQ(v3.z, 3.0f);

    const aurora::Vec4 v4{1.0f, 2.0f, 3.0f, 4.0f};
    CHECK_EQ(v4.x, 1.0f);
    CHECK_EQ(v4.y, 2.0f);
    CHECK_EQ(v4.z, 3.0f);
    CHECK_EQ(v4.w, 4.0f);

    const aurora::Vec4 from_xyz_w{aurora::Vec3{5.0f, 6.0f, 7.0f}, 8.0f};
    CHECK_EQ(from_xyz_w.x, 5.0f);
    CHECK_EQ(from_xyz_w.y, 6.0f);
    CHECK_EQ(from_xyz_w.z, 7.0f);
    CHECK_EQ(from_xyz_w.w, 8.0f);

    const aurora::Vec3 xyz = v4.xyz();
    CHECK_EQ(xyz.x, 1.0f);
    CHECK_EQ(xyz.y, 2.0f);
    CHECK_EQ(xyz.z, 3.0f);
}

AURORA_TEST(vec2_arithmetic_is_componentwise) {
    const aurora::Vec2 a{1.0f, 2.0f};
    const aurora::Vec2 b{4.0f, 6.0f};

    const aurora::Vec2 sum = a + b;
    CHECK_EQ(sum.x, 5.0f);
    CHECK_EQ(sum.y, 8.0f);

    const aurora::Vec2 difference = b - a;
    CHECK_EQ(difference.x, 3.0f);
    CHECK_EQ(difference.y, 4.0f);

    const aurora::Vec2 scaled = a * 2.0f;
    CHECK_EQ(scaled.x, 2.0f);
    CHECK_EQ(scaled.y, 4.0f);

    const aurora::Vec2 scaled_left = 2.0f * a;
    CHECK_EQ(scaled_left.x, 2.0f);
    CHECK_EQ(scaled_left.y, 4.0f);

    CHECK_NEAR(a.length(), 2.2360679f, aurora::test::k_math_tolerance);
}

AURORA_TEST(vec3_arithmetic_is_componentwise) {
    const aurora::Vec3 a{1.0f, 2.0f, 3.0f};
    const aurora::Vec3 b{4.0f, 5.0f, 6.0f};

    const aurora::Vec3 sum = a + b;
    CHECK_EQ(sum.x, 5.0f);
    CHECK_EQ(sum.y, 7.0f);
    CHECK_EQ(sum.z, 9.0f);

    const aurora::Vec3 difference = b - a;
    CHECK_EQ(difference.x, 3.0f);
    CHECK_EQ(difference.y, 3.0f);
    CHECK_EQ(difference.z, 3.0f);

    const aurora::Vec3 negated = -a;
    CHECK_EQ(negated.x, -1.0f);
    CHECK_EQ(negated.y, -2.0f);
    CHECK_EQ(negated.z, -3.0f);

    const aurora::Vec3 scaled_right = a * 2.0f;
    const aurora::Vec3 scaled_left = 2.0f * a;
    CHECK_EQ(scaled_right.x, 2.0f);
    CHECK_EQ(scaled_right.y, 4.0f);
    CHECK_EQ(scaled_right.z, 6.0f);
    CHECK_EQ(scaled_left.x, 2.0f);
    CHECK_EQ(scaled_left.y, 4.0f);
    CHECK_EQ(scaled_left.z, 6.0f);

    const aurora::Vec3 divided = b / 2.0f;
    CHECK_EQ(divided.x, 2.0f);
    CHECK_EQ(divided.y, 2.5f);
    CHECK_EQ(divided.z, 3.0f);
}

AURORA_TEST(vec4_arithmetic_is_componentwise) {
    const aurora::Vec4 a{1.0f, 2.0f, 3.0f, 4.0f};
    const aurora::Vec4 b{5.0f, 6.0f, 7.0f, 8.0f};

    const aurora::Vec4 sum = a + b;
    CHECK_EQ(sum.x, 6.0f);
    CHECK_EQ(sum.y, 8.0f);
    CHECK_EQ(sum.z, 10.0f);
    CHECK_EQ(sum.w, 12.0f);

    const aurora::Vec4 scaled = a * 3.0f;
    CHECK_EQ(scaled.x, 3.0f);
    CHECK_EQ(scaled.y, 6.0f);
    CHECK_EQ(scaled.z, 9.0f);
    CHECK_EQ(scaled.w, 12.0f);

    CHECK_EQ(aurora::dot(a, b), 70.0f);
}

AURORA_TEST(vec3_dot_and_cross_follow_right_handed_axes) {
    using aurora::Vec3;

    CHECK_EQ(aurora::dot(Vec3{1.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}), 0.0f);
    CHECK_EQ(aurora::dot(Vec3{1.0f, 2.0f, 3.0f}, Vec3{4.0f, 5.0f, 6.0f}), 32.0f);

    const Vec3 x{1.0f, 0.0f, 0.0f};
    const Vec3 y{0.0f, 1.0f, 0.0f};
    const Vec3 z{0.0f, 0.0f, 1.0f};

    const Vec3 x_cross_y = aurora::cross(x, y);
    CHECK_EQ(x_cross_y.x, 0.0f);
    CHECK_EQ(x_cross_y.y, 0.0f);
    CHECK_EQ(x_cross_y.z, 1.0f);

    const Vec3 y_cross_z = aurora::cross(y, z);
    CHECK_EQ(y_cross_z.x, 1.0f);
    CHECK_EQ(y_cross_z.y, 0.0f);
    CHECK_EQ(y_cross_z.z, 0.0f);

    const Vec3 z_cross_x = aurora::cross(z, x);
    CHECK_EQ(z_cross_x.x, 0.0f);
    CHECK_EQ(z_cross_x.y, 1.0f);
    CHECK_EQ(z_cross_x.z, 0.0f);

    const Vec3 y_cross_x = aurora::cross(y, x);
    CHECK_EQ(y_cross_x.x, 0.0f);
    CHECK_EQ(y_cross_x.y, 0.0f);
    CHECK_EQ(y_cross_x.z, -1.0f);
}

AURORA_TEST(vec3_length_and_normalized) {
    const aurora::Vec3 v{3.0f, 4.0f, 0.0f};
    CHECK_EQ(v.length_squared(), 25.0f);
    CHECK_NEAR(v.length(), 5.0f, aurora::test::k_math_tolerance);

    const aurora::Vec3 normalized = v.normalized();
    CHECK_NEAR(normalized.x, 0.6f, aurora::test::k_math_tolerance);
    CHECK_NEAR(normalized.y, 0.8f, aurora::test::k_math_tolerance);
    CHECK_NEAR(normalized.z, 0.0f, aurora::test::k_math_tolerance);
    CHECK_NEAR(normalized.length(), 1.0f, aurora::test::k_math_tolerance);

    const aurora::Vec3 zero_normalized = aurora::Vec3{}.normalized();
    CHECK_EQ(zero_normalized.x, 0.0f);
    CHECK_EQ(zero_normalized.y, 0.0f);
    CHECK_EQ(zero_normalized.z, 0.0f);
}
