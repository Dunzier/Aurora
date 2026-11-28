#include <aurora/math.hpp>

#include "harness.hpp"
#include "math_test_utils.hpp"

AURORA_TEST(look_at_moves_the_eye_to_the_view_origin) {
    const aurora::Vec3 eye{0.0f, 1.0f, 5.0f};
    const aurora::Vec3 target{0.0f, 1.0f, 0.0f};
    const aurora::Mat4 view = aurora::look_at(eye, target, aurora::Vec3{0.0f, 1.0f, 0.0f});

    CHECK_VEC4_NEAR((view * aurora::Vec4{eye, 1.0f}),
                    (aurora::Vec4{0.0f, 0.0f, 0.0f, 1.0f}), aurora::test::k_math_tolerance);

    // The target sits five units down the camera's -Z axis.
    CHECK_VEC4_NEAR((view * aurora::Vec4{target, 1.0f}),
                    (aurora::Vec4{0.0f, 0.0f, -5.0f, 1.0f}), aurora::test::k_math_tolerance);

    // A point to the eye's right stays on +X in view space.
    CHECK_VEC4_NEAR((view * aurora::Vec4{1.0f, 1.0f, 0.0f, 1.0f}),
                    (aurora::Vec4{1.0f, 0.0f, -5.0f, 1.0f}), aurora::test::k_math_tolerance);
}

AURORA_TEST(perspective_maps_near_and_far_depth_to_zero_and_one) {
    constexpr float near_plane = 1.0f;
    constexpr float far_plane = 10.0f;
    const aurora::Mat4 projection =
        aurora::perspective(aurora::test::k_half_pi, 1.0f, near_plane, far_plane);

    const aurora::Vec4 near_point =
        projection * aurora::Vec4{0.0f, 0.0f, -near_plane, 1.0f};
    CHECK_NEAR(near_point.w, near_plane, aurora::test::k_math_tolerance);
    CHECK_NEAR(near_point.z / near_point.w, 0.0f, aurora::test::k_math_tolerance);
    CHECK_NEAR(near_point.x / near_point.w, 0.0f, aurora::test::k_math_tolerance);
    CHECK_NEAR(near_point.y / near_point.w, 0.0f, aurora::test::k_math_tolerance);

    const aurora::Vec4 far_point = projection * aurora::Vec4{0.0f, 0.0f, -far_plane, 1.0f};
    CHECK_NEAR(far_point.w, far_plane, aurora::test::k_math_tolerance);
    CHECK_NEAR(far_point.z / far_point.w, 1.0f, aurora::test::k_math_tolerance);

    // With a 90-degree vertical field of view, a point one unit above the
    // camera axis at the near plane lands on the top clip edge.
    const aurora::Vec4 top = projection * aurora::Vec4{0.0f, 1.0f, -near_plane, 1.0f};
    CHECK_NEAR(top.y / top.w, 1.0f, aurora::test::k_math_tolerance);
}

AURORA_TEST(perspective_scales_x_by_aspect_and_keeps_y_up) {
    const aurora::Mat4 projection = aurora::perspective(aurora::test::k_half_pi, 2.0f, 1.0f, 10.0f);

    const aurora::Vec4 point = projection * aurora::Vec4{1.0f, 1.0f, -1.0f, 1.0f};
    CHECK_NEAR(point.x / point.w, 0.5f, aurora::test::k_math_tolerance);
    CHECK_NEAR(point.y / point.w, 1.0f, aurora::test::k_math_tolerance);

    const aurora::Vec4 below = projection * aurora::Vec4{0.0f, -1.0f, -1.0f, 1.0f};
    CHECK_NEAR(below.y / below.w, -1.0f, aurora::test::k_math_tolerance);
}

AURORA_TEST(orthographic_maps_bounds_to_clip_space) {
    constexpr float left = -2.0f;
    constexpr float right = 2.0f;
    constexpr float bottom = -1.0f;
    constexpr float top = 1.0f;
    constexpr float near_plane = 1.0f;
    constexpr float far_plane = 10.0f;
    const aurora::Mat4 projection =
        aurora::orthographic(left, right, bottom, top, near_plane, far_plane);

    const aurora::Vec4 near_bottom_left =
        projection * aurora::Vec4{left, bottom, -near_plane, 1.0f};
    CHECK_NEAR(near_bottom_left.x / near_bottom_left.w, -1.0f,
               aurora::test::k_math_tolerance);
    CHECK_NEAR(near_bottom_left.y / near_bottom_left.w, -1.0f,
               aurora::test::k_math_tolerance);
    CHECK_NEAR(near_bottom_left.z / near_bottom_left.w, 0.0f,
               aurora::test::k_math_tolerance);
    CHECK_NEAR(near_bottom_left.w, 1.0f, aurora::test::k_math_tolerance);

    const aurora::Vec4 far_top_right = projection * aurora::Vec4{right, top, -far_plane, 1.0f};
    CHECK_NEAR(far_top_right.x / far_top_right.w, 1.0f, aurora::test::k_math_tolerance);
    CHECK_NEAR(far_top_right.y / far_top_right.w, 1.0f, aurora::test::k_math_tolerance);
    CHECK_NEAR(far_top_right.z / far_top_right.w, 1.0f, aurora::test::k_math_tolerance);

    const aurora::Vec4 near_center = projection * aurora::Vec4{0.0f, 0.0f, -near_plane, 1.0f};
    CHECK_NEAR(near_center.x, 0.0f, aurora::test::k_math_tolerance);
    CHECK_NEAR(near_center.y, 0.0f, aurora::test::k_math_tolerance);
    CHECK_NEAR(near_center.z, 0.0f, aurora::test::k_math_tolerance);

    const aurora::Vec4 far_center = projection * aurora::Vec4{0.0f, 0.0f, -far_plane, 1.0f};
    CHECK_NEAR(far_center.z, 1.0f, aurora::test::k_math_tolerance);
}
