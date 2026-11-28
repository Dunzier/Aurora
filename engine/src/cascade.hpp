#pragma once

#include <aurora/math.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

namespace aurora::detail {

constexpr std::uint32_t kCascadeCount = 4;
constexpr float kCascadeLambda = 0.95F;
constexpr float kShadowDistance = 100.0F;

// The active camera's world-to-view matrix and projection parameters. A
// perspective camera uses fov_y and aspect; an orthographic camera uses xmag
// and ymag. Both use the positive near and far view-space distances.
struct CascadeCamera {
    Mat4 view;
    bool orthographic = false;
    float fov_y = 0.785398163F;
    float aspect = 1.0F;
    float xmag = 1.0F;
    float ymag = 1.0F;
    float near_plane = 0.1F;
    float far_plane = 1000.0F;
};

// The eight corners of a camera frustum, near plane first, ordered
// (-x,-y), (+x,-y), (+x,+y), (-x,+y) within each plane.
struct FrustumCorners {
    std::array<Vec3, 8> points;

    [[nodiscard]] const Vec3& near(std::size_t index) const noexcept {
        return points[index];
    }
    [[nodiscard]] const Vec3& far(std::size_t index) const noexcept {
        return points[index + 4];
    }
};

// One depth range of the view frustum with its light view-projection.
struct Cascade {
    float split = 0.0F;
    float texel_size = 0.0F;  // world units per shadow-map texel
    Mat4 view_projection;
};

struct CascadePlan {
    std::array<Cascade, kCascadeCount> cascades;
};

// The light-space fit of one cascade.
struct CascadeFit {
    Mat4 view_projection;
    Vec3 center{};  // world-space centre of the cascade bounding sphere
    float radius = 0.0F;
    float texel_size = 0.0F;
};

// Cascade splits for the four cascades over [near, min(far, kShadowDistance)].
[[nodiscard]] std::array<float, kCascadeCount> cascade_splits(float near_plane, float far_plane,
                                                              float lambda = kCascadeLambda);

[[nodiscard]] FrustumCorners frustum_corners(const CascadeCamera& camera);

// The corners of the camera frustum between two view-space distances.
[[nodiscard]] FrustumCorners slice_corners(const FrustumCorners& full_corners, float near_plane,
                                           float far_plane, float slice_near, float slice_far);

// Fits a light-space orthographic projection around the cascade corners. The
// light-space centre snaps to shadow-map texels and the extent carries one
// texel of padding, so the projection is stable under sub-texel camera motion
// and still covers the whole slice. The depth range covers the scene bounds
// along the light.
[[nodiscard]] CascadeFit fit_cascade(const FrustumCorners& corners, const Vec3& light_direction,
                                     const Vec3& scene_center, float scene_radius,
                                     std::uint32_t shadow_map_size);

[[nodiscard]] float snap_to_texel(float value, float texel_size) noexcept;

// Builds the cascades for a camera and one shadow-casting light.
[[nodiscard]] CascadePlan plan_cascaded_shadow_map(const CascadeCamera& camera,
                                                   const Vec3& light_direction,
                                                   const Vec3& scene_center, float scene_radius,
                                                   std::uint32_t shadow_map_size);

}  // namespace aurora::detail
