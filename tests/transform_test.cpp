#include <aurora/math.hpp>

#include "harness.hpp"
#include "math_test_utils.hpp"

AURORA_TEST(transform_default_is_identity) {
    const aurora::Transform transform;

    CHECK_VEC3_NEAR(transform.translation, (aurora::Vec3{0.0f, 0.0f, 0.0f}),
                    aurora::test::k_math_tolerance);
    CHECK_QUAT_NEAR(transform.rotation, aurora::Quat{}, aurora::test::k_math_tolerance);
    CHECK_VEC3_NEAR(transform.scale, (aurora::Vec3{1.0f, 1.0f, 1.0f}),
                    aurora::test::k_math_tolerance);

    const aurora::Vec3 point{1.0f, 2.0f, 3.0f};
    CHECK_VEC3_NEAR(transform.transform_point(point), point, aurora::test::k_math_tolerance);
    CHECK_MAT4_NEAR(transform.matrix(), aurora::Mat4{}, aurora::test::k_math_tolerance);
}

AURORA_TEST(transform_applies_scale_then_rotation_then_translation) {
    aurora::Transform transform;
    transform.translation = aurora::Vec3{1.0f, 2.0f, 3.0f};
    transform.rotation =
        aurora::Quat::from_axis_angle(aurora::Vec3{0.0f, 0.0f, 1.0f}, aurora::test::k_half_pi);
    transform.scale = aurora::Vec3{2.0f, 3.0f, 4.0f};

    // (1, 1, 1) scaled to (2, 3, 4), rotated 90 degrees about +Z to (-3, 2, 4),
    // then translated to (-2, 4, 7).
    const aurora::Vec3 point{1.0f, 1.0f, 1.0f};
    CHECK_VEC3_NEAR(transform.transform_point(point), (aurora::Vec3{-2.0f, 4.0f, 7.0f}),
                    aurora::test::k_math_tolerance);

    const aurora::Vec3 via_matrix =
        (transform.matrix() * aurora::Vec4{point, 1.0f}).xyz();
    CHECK_VEC3_NEAR(via_matrix, (aurora::Vec3{-2.0f, 4.0f, 7.0f}),
                    aurora::test::k_math_tolerance);
}

AURORA_TEST(transform_composition_applies_child_then_parent) {
    aurora::Transform parent;
    parent.translation = aurora::Vec3{1.0f, 0.0f, 0.0f};

    aurora::Transform child;
    child.translation = aurora::Vec3{0.0f, 2.0f, 0.0f};

    const aurora::Transform combined = parent * child;

    CHECK_VEC3_NEAR(combined.transform_point(aurora::Vec3{0.0f, 0.0f, 0.0f}),
                    (aurora::Vec3{1.0f, 2.0f, 0.0f}), aurora::test::k_math_tolerance);
    CHECK_MAT4_NEAR(combined.matrix(), parent.matrix() * child.matrix(),
                    aurora::test::k_math_tolerance);
}

AURORA_TEST(transform_composition_combines_rotation_and_uniform_scale) {
    aurora::Transform parent;
    parent.translation = aurora::Vec3{1.0f, 0.0f, 0.0f};
    parent.rotation =
        aurora::Quat::from_axis_angle(aurora::Vec3{0.0f, 0.0f, 1.0f}, aurora::test::k_half_pi);
    parent.scale = aurora::Vec3{2.0f, 2.0f, 2.0f};

    aurora::Transform child;
    child.translation = aurora::Vec3{0.0f, 1.0f, 0.0f};
    child.rotation =
        aurora::Quat::from_axis_angle(aurora::Vec3{1.0f, 0.0f, 0.0f}, aurora::test::k_half_pi);
    child.scale = aurora::Vec3{3.0f, 3.0f, 3.0f};

    const aurora::Transform combined = parent * child;
    const aurora::Mat4 expected_matrix = parent.matrix() * child.matrix();
    CHECK_MAT4_NEAR(combined.matrix(), expected_matrix, aurora::test::k_math_tolerance);

    const aurora::Vec3 point{1.0f, 2.0f, 3.0f};
    CHECK_VEC3_NEAR(combined.transform_point(point), expected_matrix.transform_point(point),
                    aurora::test::k_math_tolerance);
}

AURORA_TEST(transform_composition_documents_nonuniform_parent_scale_approximation) {
    aurora::Transform parent;
    parent.translation = aurora::Vec3{10.0f, 0.0f, 0.0f};
    parent.scale = aurora::Vec3{2.0f, 1.0f, 1.0f};

    aurora::Transform child;
    child.translation = aurora::Vec3{1.0f, 0.0f, 0.0f};
    child.rotation =
        aurora::Quat::from_axis_angle(aurora::Vec3{0.0f, 0.0f, 1.0f}, aurora::test::k_half_pi);

    const aurora::Transform combined = parent * child;
    const aurora::Vec3 point{1.0f, 1.0f, 1.0f};

    // Component-wise composition scales and rotates (1, 1, 1) to (-1, 2, 1),
    // then translates by (12, 0, 0): (11, 2, 1). A T * R * S transform cannot
    // represent this case exactly, so matrix multiplication gives a different
    // result, (10, 1, 1), as documented.
    CHECK_VEC3_NEAR(combined.transform_point(point), (aurora::Vec3{11.0f, 2.0f, 1.0f}),
                    aurora::test::k_math_tolerance);
    const aurora::Vec3 via_matrix =
        (parent.matrix() * child.matrix()).transform_point(point);
    CHECK_VEC3_NEAR(via_matrix, (aurora::Vec3{10.0f, 1.0f, 1.0f}),
                    aurora::test::k_math_tolerance);
}
