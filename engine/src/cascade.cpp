#include "cascade.hpp"

#include <algorithm>
#include <cmath>

namespace aurora::detail {
namespace {

Mat4 light_rotation(const Vec3& direction) {
    Vec3 forward = direction.normalized();
    if (forward.length() < 1e-5F) {
        forward = {0.0F, -1.0F, 0.0F};
    }
    Vec3 up{0.0F, 1.0F, 0.0F};
    if (std::abs(dot(forward, up)) > 0.99F) {
        up = {1.0F, 0.0F, 0.0F};
    }
    return look_at(Vec3{}, forward, up);
}

Vec3 lerp(const Vec3& start, const Vec3& end, float amount) noexcept {
    return start + (end - start) * amount;
}

}  // namespace

float snap_to_texel(float value, float texel_size) noexcept {
    if (!(texel_size > 0.0F)) {
        return value;
    }
    return std::round(value / texel_size) * texel_size;
}

std::array<float, kCascadeCount> cascade_splits(float near_plane, float far_plane, float lambda) {
    std::array<float, kCascadeCount> splits{};
    const float near_clamped = std::max(near_plane, 1e-4F);
    const float far_clamped = std::max(std::min(far_plane, kShadowDistance), near_clamped);
    const float blend = std::clamp(lambda, 0.0F, 1.0F);
    for (std::uint32_t index = 0; index < kCascadeCount; ++index) {
        const float fraction = static_cast<float>(index + 1) / static_cast<float>(kCascadeCount);
        const float practical = near_clamped * std::pow(far_clamped / near_clamped, fraction);
        const float uniform = near_clamped + (far_clamped - near_clamped) * fraction;
        splits[index] = blend * practical + (1.0F - blend) * uniform;
    }
    splits[kCascadeCount - 1] = far_clamped;
    return splits;
}

FrustumCorners frustum_corners(const CascadeCamera& camera) {
    const Mat4 inverse_view = camera.view.inverse_affine();
    const float tangent = std::tan(std::max(camera.fov_y, 1e-3F) * 0.5F);
    constexpr float kSigns[4][2] = {{-1.0F, -1.0F}, {1.0F, -1.0F}, {1.0F, 1.0F}, {-1.0F, 1.0F}};
    FrustumCorners corners;
    std::size_t index = 0;
    for (int plane = 0; plane < 2; ++plane) {
        const float distance = plane == 0 ? camera.near_plane : camera.far_plane;
        const float half_height = camera.orthographic ? camera.ymag : distance * tangent;
        const float half_width = camera.orthographic ? camera.xmag : half_height * camera.aspect;
        for (const auto& sign : kSigns) {
            const Vec3 view_point{sign[0] * half_width, sign[1] * half_height, -distance};
            corners.points[index++] = inverse_view.transform_point(view_point);
        }
    }
    return corners;
}

FrustumCorners slice_corners(const FrustumCorners& full_corners, float near_plane, float far_plane,
                             float slice_near, float slice_far) {
    const float range = std::max(far_plane - near_plane, 1e-6F);
    const float start_fraction = std::clamp((slice_near - near_plane) / range, 0.0F, 1.0F);
    const float end_fraction = std::clamp((slice_far - near_plane) / range, 0.0F, 1.0F);
    FrustumCorners corners;
    for (std::size_t index = 0; index < 4; ++index) {
        corners.points[index] =
            lerp(full_corners.near(index), full_corners.far(index), start_fraction);
        corners.points[index + 4] =
            lerp(full_corners.near(index), full_corners.far(index), end_fraction);
    }
    return corners;
}

CascadeFit fit_cascade(const FrustumCorners& corners, const Vec3& light_direction,
                       const Vec3& scene_center, float scene_radius,
                       std::uint32_t shadow_map_size) {
    // The mean corner depends only on the camera's shape, so the radius stays
    // constant under camera rotation.
    Vec3 center{};
    for (const Vec3& corner : corners.points) {
        center = center + corner;
    }
    center = center / static_cast<float>(corners.points.size());
    float radius = 0.0F;
    for (const Vec3& corner : corners.points) {
        radius = std::max(radius, (corner - center).length());
    }
    radius = std::max(radius, 1e-3F);

    const float map_size = static_cast<float>(std::max(shadow_map_size, 1U));
    const float texel_size = 2.0F * radius / std::max(map_size - 2.0F, 1.0F);
    const float extent = radius + texel_size;

    const Mat4 rotation = light_rotation(light_direction);
    const Vec3 cascade_center_in_light = rotation.transform_direction(center);
    const float snapped_x = snap_to_texel(cascade_center_in_light.x, texel_size);
    const float snapped_y = snap_to_texel(cascade_center_in_light.y, texel_size);

    // Place the scene bounds in front of the light so the depth range covers
    // every caster. The offset depends on scene bounds, not the moving camera.
    const float scene_radius_clamped = std::max(scene_radius, 1e-3F);
    const float scene_light_depth =
        static_cast<float>(rotation.transform_direction(scene_center).z);
    const float depth_center = scene_radius_clamped + 1.0F;
    const float near_plane = depth_center - scene_radius_clamped;
    const float far_plane = depth_center + scene_radius_clamped;

    const Mat4 view =
        Mat4::translation({-snapped_x, -snapped_y, -depth_center - scene_light_depth}) * rotation;
    const Mat4 projection = orthographic(-extent, extent, -extent, extent, near_plane, far_plane);

    CascadeFit fit;
    fit.view_projection = projection * view;
    fit.center = center;
    fit.radius = radius;
    fit.texel_size = texel_size;
    return fit;
}

CascadePlan plan_cascaded_shadow_map(const CascadeCamera& camera, const Vec3& light_direction,
                                     const Vec3& scene_center, float scene_radius,
                                     std::uint32_t shadow_map_size) {
    CascadePlan plan;
    const std::array<float, kCascadeCount> splits =
        cascade_splits(camera.near_plane, camera.far_plane);
    const FrustumCorners full_corners = frustum_corners(camera);

    float slice_near = camera.near_plane;
    for (std::uint32_t index = 0; index < kCascadeCount; ++index) {
        const float slice_far = splits[index];
        const FrustumCorners corners =
            slice_corners(full_corners, camera.near_plane, camera.far_plane, slice_near, slice_far);
        const CascadeFit fit =
            fit_cascade(corners, light_direction, scene_center, scene_radius, shadow_map_size);
        plan.cascades[index].split = slice_far;
        plan.cascades[index].texel_size = fit.texel_size;
        plan.cascades[index].view_projection = fit.view_projection;
        slice_near = slice_far;
    }
    return plan;
}

}  // namespace aurora::detail
