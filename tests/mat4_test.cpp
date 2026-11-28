#include <aurora/math.hpp>

#include "harness.hpp"
#include "math_test_utils.hpp"

AURORA_TEST(mat4_default_constructs_identity) {
    const aurora::Mat4 matrix;
    for (std::size_t column = 0; column < matrix.columns.size(); ++column) {
        for (std::size_t row = 0; row < 4; ++row) {
            const float expected = column == row ? 1.0f : 0.0f;
            CHECK_EQ(matrix[column][row], expected);
        }
    }
}

AURORA_TEST(mat4_stores_columns_in_column_major_order) {
    const aurora::Mat4 matrix{
        aurora::Vec4{1.0f, 2.0f, 3.0f, 4.0f},
        aurora::Vec4{5.0f, 6.0f, 7.0f, 8.0f},
        aurora::Vec4{9.0f, 10.0f, 11.0f, 12.0f},
        aurora::Vec4{13.0f, 14.0f, 15.0f, 16.0f},
    };

    CHECK_EQ(matrix[0][0], 1.0f);
    CHECK_EQ(matrix[0][3], 4.0f);
    CHECK_EQ(matrix[1][0], 5.0f);
    CHECK_EQ(matrix[3][0], 13.0f);
    CHECK_EQ(matrix[3][3], 16.0f);

    const aurora::Vec4 product = matrix * aurora::Vec4{1.0f, 0.0f, 0.0f, 0.0f};
    CHECK_EQ(product.x, 1.0f);
    CHECK_EQ(product.y, 2.0f);
    CHECK_EQ(product.z, 3.0f);
    CHECK_EQ(product.w, 4.0f);
}

AURORA_TEST(mat4_translation_moves_points_but_not_directions) {
    const aurora::Mat4 translation = aurora::Mat4::translation(aurora::Vec3{1.0f, 2.0f, 3.0f});

    CHECK_VEC3_NEAR(translation.transform_point(aurora::Vec3{1.0f, 1.0f, 1.0f}),
                    (aurora::Vec3{2.0f, 3.0f, 4.0f}), aurora::test::k_math_tolerance);
    CHECK_VEC3_NEAR(translation.transform_direction(aurora::Vec3{1.0f, 1.0f, 1.0f}),
                    (aurora::Vec3{1.0f, 1.0f, 1.0f}), aurora::test::k_math_tolerance);

    CHECK_EQ(translation[3][0], 1.0f);
    CHECK_EQ(translation[3][1], 2.0f);
    CHECK_EQ(translation[3][2], 3.0f);
    CHECK_EQ(translation[3][3], 1.0f);
}

AURORA_TEST(mat4_scale_factory_scales_each_axis) {
    const aurora::Mat4 non_uniform = aurora::Mat4::scale(aurora::Vec3{2.0f, 3.0f, 4.0f});
    CHECK_VEC3_NEAR(non_uniform.transform_point(aurora::Vec3{1.0f, 1.0f, 1.0f}),
                    (aurora::Vec3{2.0f, 3.0f, 4.0f}), aurora::test::k_math_tolerance);

    const aurora::Mat4 uniform = aurora::Mat4::scale(2.0f);
    CHECK_VEC3_NEAR(uniform.transform_point(aurora::Vec3{1.0f, 2.0f, 3.0f}),
                    (aurora::Vec3{2.0f, 4.0f, 6.0f}), aurora::test::k_math_tolerance);
}

AURORA_TEST(mat4_rotation_factories_follow_right_hand_rule) {
    using aurora::Vec3;

    const aurora::Mat4 rotation_x = aurora::Mat4::rotation_x(aurora::test::k_half_pi);
    CHECK_VEC3_NEAR(rotation_x.transform_point(Vec3{0.0f, 1.0f, 0.0f}), (Vec3{0.0f, 0.0f, 1.0f}),
                    aurora::test::k_math_tolerance);
    CHECK_VEC3_NEAR(rotation_x.transform_point(Vec3{0.0f, 0.0f, 1.0f}), (Vec3{0.0f, -1.0f, 0.0f}),
                    aurora::test::k_math_tolerance);

    const aurora::Mat4 rotation_y = aurora::Mat4::rotation_y(aurora::test::k_half_pi);
    CHECK_VEC3_NEAR(rotation_y.transform_point(Vec3{0.0f, 0.0f, 1.0f}), (Vec3{1.0f, 0.0f, 0.0f}),
                    aurora::test::k_math_tolerance);
    CHECK_VEC3_NEAR(rotation_y.transform_point(Vec3{1.0f, 0.0f, 0.0f}), (Vec3{0.0f, 0.0f, -1.0f}),
                    aurora::test::k_math_tolerance);

    const aurora::Mat4 rotation_z = aurora::Mat4::rotation_z(aurora::test::k_half_pi);
    CHECK_VEC3_NEAR(rotation_z.transform_point(Vec3{1.0f, 0.0f, 0.0f}), (Vec3{0.0f, 1.0f, 0.0f}),
                    aurora::test::k_math_tolerance);
    CHECK_VEC3_NEAR(rotation_z.transform_point(Vec3{0.0f, 1.0f, 0.0f}), (Vec3{-1.0f, 0.0f, 0.0f}),
                    aurora::test::k_math_tolerance);
}

AURORA_TEST(mat4_multiplication_applies_the_right_hand_matrix_first) {
    const aurora::Mat4 translation = aurora::Mat4::translation(aurora::Vec3{1.0f, 0.0f, 0.0f});
    const aurora::Mat4 scale = aurora::Mat4::scale(2.0f);
    const aurora::Vec3 point{1.0f, 1.0f, 1.0f};

    CHECK_VEC3_NEAR((translation * scale).transform_point(point), (aurora::Vec3{3.0f, 2.0f, 2.0f}),
                    aurora::test::k_math_tolerance);
    CHECK_VEC3_NEAR(translation.transform_point(scale.transform_point(point)),
                    (aurora::Vec3{3.0f, 2.0f, 2.0f}), aurora::test::k_math_tolerance);
    CHECK_VEC3_NEAR((scale * translation).transform_point(point), (aurora::Vec3{4.0f, 2.0f, 2.0f}),
                    aurora::test::k_math_tolerance);

    const aurora::Mat4 identity;
    CHECK_MAT4_NEAR(identity * scale, scale, aurora::test::k_math_tolerance);
    CHECK_MAT4_NEAR(scale * identity, scale, aurora::test::k_math_tolerance);
}

AURORA_TEST(mat4_rotations_compose_in_order) {
    const aurora::Mat4 rotation_x = aurora::Mat4::rotation_x(aurora::test::k_half_pi);
    const aurora::Mat4 rotation_z = aurora::Mat4::rotation_z(aurora::test::k_half_pi);

    CHECK_VEC3_NEAR((rotation_z * rotation_x).transform_point(aurora::Vec3{1.0f, 0.0f, 0.0f}),
                    (aurora::Vec3{0.0f, 1.0f, 0.0f}), aurora::test::k_math_tolerance);
    CHECK_VEC3_NEAR((rotation_x * rotation_z).transform_point(aurora::Vec3{1.0f, 0.0f, 0.0f}),
                    (aurora::Vec3{0.0f, 0.0f, 1.0f}), aurora::test::k_math_tolerance);
}

AURORA_TEST(mat4_inverse_affine_round_trips_translation_rotation_and_scale) {
    const aurora::Mat4 matrix = aurora::Mat4::translation(aurora::Vec3{3.0f, -2.0f, 5.0f}) *
                                aurora::Mat4::rotation_y(0.7f) * aurora::Mat4::rotation_x(-0.4f) *
                                aurora::Mat4::scale(aurora::Vec3{2.0f, 3.0f, 4.0f});
    const aurora::Mat4 identity;

    CHECK_MAT4_NEAR(matrix * matrix.inverse_affine(), identity, 1e-5f);
    CHECK_MAT4_NEAR(matrix.inverse_affine() * matrix, identity, 1e-5f);

    const aurora::Vec3 point{1.5f, -0.5f, 2.0f};
    const aurora::Vec3 transformed = matrix.transform_point(point);
    CHECK_VEC3_NEAR(matrix.inverse_affine().transform_point(transformed), point, 1e-5f);
}

AURORA_TEST(mat4_inverse_affine_returns_identity_for_a_singular_matrix) {
    const aurora::Mat4 singular = aurora::Mat4::scale(aurora::Vec3{0.0f, 1.0f, 1.0f});
    CHECK_MAT4_NEAR(singular.inverse_affine(), aurora::Mat4{}, 1e-6f);
}
