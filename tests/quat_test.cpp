#include <aurora/math.hpp>

#include "harness.hpp"
#include "math_test_utils.hpp"

AURORA_TEST(quat_default_is_identity_rotation) {
    const aurora::Quat quaternion;
    CHECK_EQ(quaternion.x, 0.0f);
    CHECK_EQ(quaternion.y, 0.0f);
    CHECK_EQ(quaternion.z, 0.0f);
    CHECK_EQ(quaternion.w, 1.0f);
    CHECK_NEAR(quaternion.length(), 1.0f, aurora::test::k_math_tolerance);

    CHECK_VEC3_NEAR(quaternion.rotate(aurora::Vec3{1.0f, 2.0f, 3.0f}),
                    (aurora::Vec3{1.0f, 2.0f, 3.0f}), aurora::test::k_math_tolerance);
}

AURORA_TEST(quat_from_axis_angle_rotates_by_right_hand_rule) {
    using aurora::Vec3;

    const aurora::Quat rotation_x = aurora::Quat::from_axis_angle(Vec3{1.0f, 0.0f, 0.0f}, aurora::test::k_half_pi);
    CHECK_VEC3_NEAR(rotation_x.rotate(Vec3{0.0f, 1.0f, 0.0f}),
                    (Vec3{0.0f, 0.0f, 1.0f}), aurora::test::k_math_tolerance);
    CHECK_VEC3_NEAR(rotation_x.rotate(Vec3{0.0f, 0.0f, 1.0f}),
                    (Vec3{0.0f, -1.0f, 0.0f}), aurora::test::k_math_tolerance);

    const aurora::Quat rotation_y = aurora::Quat::from_axis_angle(Vec3{0.0f, 1.0f, 0.0f}, aurora::test::k_half_pi);
    CHECK_VEC3_NEAR(rotation_y.rotate(Vec3{0.0f, 0.0f, 1.0f}),
                    (Vec3{1.0f, 0.0f, 0.0f}), aurora::test::k_math_tolerance);
    CHECK_VEC3_NEAR(rotation_y.rotate(Vec3{1.0f, 0.0f, 0.0f}),
                    (Vec3{0.0f, 0.0f, -1.0f}), aurora::test::k_math_tolerance);

    const aurora::Quat rotation_z = aurora::Quat::from_axis_angle(Vec3{0.0f, 0.0f, 1.0f}, aurora::test::k_half_pi);
    CHECK_VEC3_NEAR(rotation_z.rotate(Vec3{1.0f, 0.0f, 0.0f}),
                    (Vec3{0.0f, 1.0f, 0.0f}), aurora::test::k_math_tolerance);
    CHECK_VEC3_NEAR(rotation_z.rotate(Vec3{0.0f, 1.0f, 0.0f}),
                    (Vec3{-1.0f, 0.0f, 0.0f}), aurora::test::k_math_tolerance);

    CHECK_NEAR(rotation_y.length(), 1.0f, aurora::test::k_math_tolerance);
}

AURORA_TEST(quat_from_axis_angle_normalizes_the_axis) {
    const aurora::Quat from_unit_axis =
        aurora::Quat::from_axis_angle(aurora::Vec3{0.0f, 1.0f, 0.0f}, aurora::test::k_half_pi);
    const aurora::Quat from_scaled_axis =
        aurora::Quat::from_axis_angle(aurora::Vec3{0.0f, 5.0f, 0.0f}, aurora::test::k_half_pi);

    CHECK_QUAT_NEAR(from_scaled_axis, from_unit_axis, aurora::test::k_math_tolerance);
    CHECK_NEAR(from_scaled_axis.length(), 1.0f, aurora::test::k_math_tolerance);
}

AURORA_TEST(quat_from_zero_axis_is_identity) {
    const aurora::Quat quaternion =
        aurora::Quat::from_axis_angle(aurora::Vec3{0.0f, 0.0f, 0.0f}, aurora::test::k_half_pi);

    CHECK_QUAT_NEAR(quaternion, aurora::Quat{}, aurora::test::k_math_tolerance);
    CHECK_VEC3_NEAR(quaternion.rotate(aurora::Vec3{1.0f, 2.0f, 3.0f}),
                    (aurora::Vec3{1.0f, 2.0f, 3.0f}), aurora::test::k_math_tolerance);
}

AURORA_TEST(quat_composition_applies_the_right_rotation_first) {
    const aurora::Quat rotation_x =
        aurora::Quat::from_axis_angle(aurora::Vec3{1.0f, 0.0f, 0.0f}, aurora::test::k_half_pi);
    const aurora::Quat rotation_y =
        aurora::Quat::from_axis_angle(aurora::Vec3{0.0f, 1.0f, 0.0f}, aurora::test::k_half_pi);
    const aurora::Vec3 vector{1.0f, 2.0f, 3.0f};

    CHECK_VEC3_NEAR((rotation_x * rotation_y).rotate(vector),
                    rotation_x.rotate(rotation_y.rotate(vector)),
                    aurora::test::k_math_tolerance);
    CHECK_VEC3_NEAR((rotation_y * rotation_x).rotate(vector),
                    rotation_y.rotate(rotation_x.rotate(vector)),
                    aurora::test::k_math_tolerance);
}

AURORA_TEST(quat_conjugate_undoes_rotation) {
    const aurora::Vec3 axis = aurora::Vec3{1.0f, 2.0f, 3.0f}.normalized();
    const aurora::Quat quaternion = aurora::Quat::from_axis_angle(axis, 0.7f);
    const aurora::Vec3 vector{1.0f, 2.0f, 3.0f};

    const aurora::Quat conjugate = quaternion.conjugate();
    CHECK_EQ(conjugate.x, -quaternion.x);
    CHECK_EQ(conjugate.y, -quaternion.y);
    CHECK_EQ(conjugate.z, -quaternion.z);
    CHECK_EQ(conjugate.w, quaternion.w);

    CHECK_VEC3_NEAR(conjugate.rotate(quaternion.rotate(vector)), vector,
                    aurora::test::k_math_tolerance);
}

AURORA_TEST(quat_to_matrix_matches_rotating_a_vector) {
    const aurora::Vec3 axis = aurora::Vec3{1.0f, 2.0f, 3.0f}.normalized();
    const aurora::Quat quaternion = aurora::Quat::from_axis_angle(axis, 0.7f);
    const aurora::Vec3 vector{0.3f, -1.2f, 2.0f};

    const aurora::Vec3 via_matrix =
        (quaternion.to_matrix() * aurora::Vec4{vector, 0.0f}).xyz();

    CHECK_VEC3_NEAR(via_matrix, quaternion.rotate(vector), aurora::test::k_math_tolerance);
}
