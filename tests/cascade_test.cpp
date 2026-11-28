#include "cascade.hpp"

#include <algorithm>
#include <cmath>

#include "harness.hpp"
#include "math_test_utils.hpp"

namespace {

using aurora::Mat4;
using aurora::Vec3;
using aurora::Vec4;
using aurora::detail::CascadeCamera;
using aurora::detail::FrustumCorners;

CascadeCamera perspective_camera() {
    CascadeCamera camera;
    camera.fov_y = 1.570796327F;  // 90 degrees, so tan(fov / 2) is 1.
    camera.aspect = 1.0F;
    camera.near_plane = 1.0F;
    camera.far_plane = 10.0F;
    return camera;
}

void check_inside_clip(const Mat4& view_projection, const Vec3& point) {
    const Vec4 clip = view_projection * Vec4{point, 1.0F};
    CHECK(clip.w > 0.0F);
    if (!(clip.w > 0.0F)) {
        return;
    }
    const Vec3 ndc = clip.xyz() / clip.w;
    CHECK(ndc.x >= -1.01F && ndc.x <= 1.01F);
    CHECK(ndc.y >= -1.01F && ndc.y <= 1.01F);
    CHECK(ndc.z >= -0.01F && ndc.z <= 1.01F);
}

void check_depth_inside(const Mat4& view_projection, const Vec3& point) {
    const Vec4 clip = view_projection * Vec4{point, 1.0F};
    CHECK(clip.w > 0.0F);
    if (!(clip.w > 0.0F)) {
        return;
    }
    const float depth = clip.z / clip.w;
    CHECK(depth >= -0.01F && depth <= 1.01F);
}

FrustumCorners perspective_slice() {
    const FrustumCorners corners = aurora::detail::frustum_corners(perspective_camera());
    return aurora::detail::slice_corners(corners, 1.0F, 10.0F, 2.0F, 5.0F);
}

}  // namespace

AURORA_TEST(cascaded_shadow_map_splits_follow_the_practical_scheme) {
    const std::array<float, aurora::detail::kCascadeCount> splits =
        aurora::detail::cascade_splits(0.1F, 1000.0F);
    CHECK_NEAR(splits[0], 1.787974, 1e-3);
    CHECK_NEAR(splits[1], 5.506664, 1e-3);
    CHECK_NEAR(splits[2], 20.644904, 1e-3);
    CHECK_NEAR(splits[3], 100.0, 1e-4);
    for (std::size_t index = 1; index < splits.size(); ++index) {
        CHECK(splits[index] > splits[index - 1]);
    }

    // A camera whose far plane is inside the shadow distance keeps it.
    const auto short_far = aurora::detail::cascade_splits(0.1F, 50.0F);
    CHECK_NEAR(short_far[3], 50.0, 1e-4);
}

AURORA_TEST(cascade_corners_cover_a_perspective_frustum) {
    const FrustumCorners corners = aurora::detail::frustum_corners(perspective_camera());
    CHECK_NEAR(corners.points[0].x, -1.0, 1e-5);
    CHECK_NEAR(corners.points[0].y, -1.0, 1e-5);
    CHECK_NEAR(corners.points[0].z, -1.0, 1e-5);
    CHECK_NEAR(corners.points[1].x, 1.0, 1e-5);
    CHECK_NEAR(corners.points[3].y, 1.0, 1e-5);
    CHECK_NEAR(corners.points[4].x, -10.0, 1e-4);
    CHECK_NEAR(corners.points[4].z, -10.0, 1e-4);

    const FrustumCorners slice = perspective_slice();
    CHECK_NEAR(slice.points[0].z, -2.0, 1e-5);
    CHECK_NEAR(slice.points[0].x, -2.0, 1e-5);
    CHECK_NEAR(slice.points[4].z, -5.0, 1e-5);
    CHECK_NEAR(slice.points[4].x, -5.0, 1e-5);
}

AURORA_TEST(cascade_corners_cover_an_orthographic_frustum) {
    CascadeCamera camera;
    camera.orthographic = true;
    camera.xmag = 2.0F;
    camera.ymag = 3.0F;
    camera.near_plane = 1.0F;
    camera.far_plane = 10.0F;
    const FrustumCorners corners = aurora::detail::frustum_corners(camera);
    CHECK_NEAR(corners.points[0].x, -2.0, 1e-5);
    CHECK_NEAR(corners.points[0].y, -3.0, 1e-5);
    CHECK_NEAR(corners.points[0].z, -1.0, 1e-5);
    CHECK_NEAR(corners.points[4].x, -2.0, 1e-5);
    CHECK_NEAR(corners.points[4].z, -10.0, 1e-5);

    const FrustumCorners slice = aurora::detail::slice_corners(corners, 1.0F, 10.0F, 2.0F, 5.0F);
    CHECK_NEAR(slice.points[0].x, -2.0, 1e-5);
    CHECK_NEAR(slice.points[0].z, -2.0, 1e-5);
    CHECK_NEAR(slice.points[4].x, -2.0, 1e-5);
    CHECK_NEAR(slice.points[4].z, -5.0, 1e-5);
}

AURORA_TEST(cascade_fits_the_slice_inside_the_light_clip) {
    const FrustumCorners slice = perspective_slice();
    const aurora::detail::CascadeFit fit = aurora::detail::fit_cascade(
        slice, Vec3{0.0F, -1.0F, 0.0F}, Vec3{0.0F, 0.0F, -3.5F}, 10.0F, 2048);
    CHECK(fit.radius > 0.0F);
    CHECK(fit.texel_size > 0.0F);
    // World units per texel, with one texel of padding on each side.
    CHECK_NEAR(fit.texel_size, 2.0F * fit.radius / (2048.0F - 2.0F), 1e-6);
    CHECK(fit.center.z < -2.0F && fit.center.z > -5.0F);
    CHECK_NEAR(fit.center.x, 0.0, 1e-4);
    CHECK_NEAR(fit.center.y, 0.0, 1e-4);
    for (const Vec3& corner : slice.points) {
        check_inside_clip(fit.view_projection, corner);
    }
}

AURORA_TEST(cascade_depth_range_covers_the_scene_bounds) {
    const FrustumCorners slice = perspective_slice();
    const Vec3 scene_center{2.0F, -3.0F, 5.0F};
    const float scene_radius = 6.0F;
    const Vec3 light_direction{0.0F, -1.0F, 0.0F};
    const aurora::detail::CascadeFit fit =
        aurora::detail::fit_cascade(slice, light_direction, scene_center, scene_radius, 2048);
    // The sphere's extremes along the light must land inside the light clip's
    // depth range; their lateral position is outside this cascade's box.
    check_depth_inside(fit.view_projection, scene_center + light_direction * scene_radius);
    check_depth_inside(fit.view_projection, scene_center - light_direction * scene_radius);
}

AURORA_TEST(cascade_snapping_stabilizes_sub_texel_camera_motion) {
    CHECK_NEAR(aurora::detail::snap_to_texel(10.1F, 0.5F), 10.0, 1e-6);
    CHECK_NEAR(aurora::detail::snap_to_texel(10.3F, 0.5F), 10.5, 1e-6);

    const FrustumCorners slice = perspective_slice();
    const aurora::detail::CascadeFit still =
        aurora::detail::fit_cascade(slice, Vec3{0.0F, -1.0F, 0.0F}, Vec3{}, 10.0F, 2048);

    const float shift = still.texel_size * 0.25F;
    CascadeCamera moved = perspective_camera();
    moved.view = Mat4::translation({-shift, 0.0F, 0.0F});
    const FrustumCorners moved_corners = aurora::detail::frustum_corners(moved);
    const FrustumCorners moved_slice =
        aurora::detail::slice_corners(moved_corners, 1.0F, 10.0F, 2.0F, 5.0F);
    const aurora::detail::CascadeFit shifted =
        aurora::detail::fit_cascade(moved_slice, Vec3{0.0F, -1.0F, 0.0F}, Vec3{}, 10.0F, 2048);

    CHECK_NEAR(shifted.center.x - still.center.x, shift, 1e-6);
    CHECK_NEAR(shifted.radius, still.radius, 1e-6);
    CHECK_MAT4_NEAR(shifted.view_projection, still.view_projection, 1e-5F);
}

AURORA_TEST(cascade_radius_is_stable_under_camera_rotation) {
    const FrustumCorners slice = perspective_slice();
    const aurora::detail::CascadeFit still =
        aurora::detail::fit_cascade(slice, Vec3{0.0F, -1.0F, 0.0F}, Vec3{}, 10.0F, 2048);

    CascadeCamera yawed = perspective_camera();
    yawed.view = Mat4::rotation_y(0.5F);
    const FrustumCorners yawed_corners = aurora::detail::frustum_corners(yawed);
    const FrustumCorners yawed_slice =
        aurora::detail::slice_corners(yawed_corners, 1.0F, 10.0F, 2.0F, 5.0F);
    const aurora::detail::CascadeFit rotated =
        aurora::detail::fit_cascade(yawed_slice, Vec3{0.0F, -1.0F, 0.0F}, Vec3{}, 10.0F, 2048);

    CHECK_NEAR(rotated.radius, still.radius, 1e-5);
    CHECK_NEAR(rotated.texel_size, still.texel_size, 1e-5);
}

AURORA_TEST(cascaded_shadow_map_plan_handles_perspective_and_orthographic_cameras) {
    CascadeCamera perspective = perspective_camera();
    perspective.near_plane = 0.1F;
    perspective.far_plane = 1000.0F;
    const aurora::detail::CascadePlan plan = aurora::detail::plan_cascaded_shadow_map(
        perspective, Vec3{0.0F, -1.0F, 0.0F}, Vec3{}, 10.0F, 2048);
    CHECK_NEAR(plan.cascades[3].split, 100.0, 1e-4);
    for (const aurora::detail::Cascade& cascade : plan.cascades) {
        CHECK(cascade.split > 0.0F);
        for (std::size_t column = 0; column < 4; ++column) {
            const Vec4& values = cascade.view_projection[column];
            CHECK(std::isfinite(values.x) && std::isfinite(values.y) && std::isfinite(values.z) &&
                  std::isfinite(values.w));
        }
    }

    CascadeCamera orthographic;
    orthographic.orthographic = true;
    orthographic.xmag = 5.0F;
    orthographic.ymag = 4.0F;
    orthographic.near_plane = 0.1F;
    orthographic.far_plane = 50.0F;
    const aurora::detail::CascadePlan ortho_plan = aurora::detail::plan_cascaded_shadow_map(
        orthographic, Vec3{0.0F, -1.0F, 0.0F}, Vec3{}, 10.0F, 2048);
    CHECK_NEAR(ortho_plan.cascades[3].split, 50.0, 1e-4);
    CHECK(ortho_plan.cascades[0].split < ortho_plan.cascades[1].split);
}
