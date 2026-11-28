#pragma once

// Aurora's hand-written math library.
//
// Conventions
// -----------
// - Scalars are 32-bit floats; angles are radians.
// - Vectors are column vectors and matrices multiply them on the left:
//   v' = M * v. Matrix multiplication therefore reads right to left: in
//   A * B, B is applied to a vector first.
// - Matrices are column-major. Mat4::columns[c] is column c, and the element
//   at row r of column c is m[c][r]. The translation of an affine matrix
//   lives in column 3.
// - The coordinate system is right-handed and Y-up: +X points right, +Y up,
//   and +Z toward the viewer. Cameras look down their local -Z axis, and
//   rotations follow the right-hand rule about their axis.
// - Transform stores translation, then rotation, then scale, so its matrix is
//   T * R * S: a point is scaled first, then rotated, then translated.
//   Composing transforms follows parent * child; the child is applied first.
// - Projections map view-space depth [-near, -far] to clip-space depth
//   [0, 1], matching Vulkan's zero-to-one depth range. +Y stays up in clip
//   space; Vulkan's clip space has +Y pointing down, so the renderer sets a
//   viewport with a negative height (core in Vulkan 1.1) to flip Y. That flip
//   also reverses triangle winding, so front faces follow the viewport.
// - No third-party math library is used (ADR-0001).

#include <array>
#include <cmath>
#include <cstddef>

namespace aurora {

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    constexpr Vec2() noexcept = default;
    constexpr Vec2(float x_value, float y_value) noexcept : x(x_value), y(y_value) {}

    [[nodiscard]] constexpr Vec2 operator+(const Vec2& other) const noexcept {
        return {x + other.x, y + other.y};
    }

    [[nodiscard]] constexpr Vec2 operator-(const Vec2& other) const noexcept {
        return {x - other.x, y - other.y};
    }

    [[nodiscard]] constexpr Vec2 operator-() const noexcept {
        return {-x, -y};
    }

    [[nodiscard]] constexpr Vec2 operator*(float scalar) const noexcept {
        return {x * scalar, y * scalar};
    }

    [[nodiscard]] constexpr Vec2 operator/(float scalar) const noexcept {
        return {x / scalar, y / scalar};
    }

    [[nodiscard]] constexpr float length_squared() const noexcept {
        return x * x + y * y;
    }

    [[nodiscard]] float length() const noexcept {
        return std::sqrt(length_squared());
    }

    // A zero vector normalizes to zero.
    [[nodiscard]] Vec2 normalized() const noexcept {
        const float magnitude = length();
        if (magnitude == 0.0f) {
            return {};
        }
        return *this / magnitude;
    }
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    constexpr Vec3() noexcept = default;
    constexpr Vec3(float x_value, float y_value, float z_value) noexcept
        : x(x_value), y(y_value), z(z_value) {}

    [[nodiscard]] constexpr Vec3 operator+(const Vec3& other) const noexcept {
        return {x + other.x, y + other.y, z + other.z};
    }

    [[nodiscard]] constexpr Vec3 operator-(const Vec3& other) const noexcept {
        return {x - other.x, y - other.y, z - other.z};
    }

    [[nodiscard]] constexpr Vec3 operator-() const noexcept {
        return {-x, -y, -z};
    }

    [[nodiscard]] constexpr Vec3 operator*(float scalar) const noexcept {
        return {x * scalar, y * scalar, z * scalar};
    }

    [[nodiscard]] constexpr Vec3 operator/(float scalar) const noexcept {
        return {x / scalar, y / scalar, z / scalar};
    }

    [[nodiscard]] constexpr float length_squared() const noexcept {
        return x * x + y * y + z * z;
    }

    [[nodiscard]] float length() const noexcept {
        return std::sqrt(length_squared());
    }

    // A zero vector normalizes to zero.
    [[nodiscard]] Vec3 normalized() const noexcept {
        const float magnitude = length();
        if (magnitude == 0.0f) {
            return {};
        }
        return *this / magnitude;
    }
};

[[nodiscard]] constexpr Vec2 operator*(float scalar, const Vec2& vector) noexcept {
    return vector * scalar;
}

[[nodiscard]] constexpr Vec3 operator*(float scalar, const Vec3& vector) noexcept {
    return vector * scalar;
}

[[nodiscard]] constexpr float dot(const Vec2& a, const Vec2& b) noexcept {
    return a.x * b.x + a.y * b.y;
}

[[nodiscard]] constexpr float dot(const Vec3& a, const Vec3& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// Right-handed cross product: cross(+X, +Y) = +Z.
[[nodiscard]] constexpr Vec3 cross(const Vec3& a, const Vec3& b) noexcept {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

struct Vec4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;

    constexpr Vec4() noexcept = default;
    constexpr Vec4(float x_value, float y_value, float z_value, float w_value) noexcept
        : x(x_value), y(y_value), z(z_value), w(w_value) {}
    constexpr Vec4(const Vec3& xyz, float w_value) noexcept
        : x(xyz.x), y(xyz.y), z(xyz.z), w(w_value) {}

    [[nodiscard]] constexpr Vec3 xyz() const noexcept {
        return {x, y, z};
    }

    // Component access in x, y, z, w order, for generic loops such as
    // iterating a Mat4 column.
    constexpr float& operator[](std::size_t component) noexcept {
        switch (component) {
            case 0:
                return x;
            case 1:
                return y;
            case 2:
                return z;
            default:
                return w;
        }
    }

    [[nodiscard]] constexpr const float& operator[](std::size_t component) const noexcept {
        switch (component) {
            case 0:
                return x;
            case 1:
                return y;
            case 2:
                return z;
            default:
                return w;
        }
    }

    [[nodiscard]] constexpr Vec4 operator+(const Vec4& other) const noexcept {
        return {x + other.x, y + other.y, z + other.z, w + other.w};
    }

    [[nodiscard]] constexpr Vec4 operator-(const Vec4& other) const noexcept {
        return {x - other.x, y - other.y, z - other.z, w - other.w};
    }

    [[nodiscard]] constexpr Vec4 operator-() const noexcept {
        return {-x, -y, -z, -w};
    }

    [[nodiscard]] constexpr Vec4 operator*(float scalar) const noexcept {
        return {x * scalar, y * scalar, z * scalar, w * scalar};
    }

    [[nodiscard]] constexpr Vec4 operator/(float scalar) const noexcept {
        return {x / scalar, y / scalar, z / scalar, w / scalar};
    }

    [[nodiscard]] constexpr float length_squared() const noexcept {
        return x * x + y * y + z * z + w * w;
    }

    [[nodiscard]] float length() const noexcept {
        return std::sqrt(length_squared());
    }

    // A zero vector normalizes to zero.
    [[nodiscard]] Vec4 normalized() const noexcept {
        const float magnitude = length();
        if (magnitude == 0.0f) {
            return {};
        }
        return *this / magnitude;
    }
};

[[nodiscard]] constexpr Vec4 operator*(float scalar, const Vec4& vector) noexcept {
    return vector * scalar;
}

[[nodiscard]] constexpr float dot(const Vec4& a, const Vec4& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

// A 4x4 column-major matrix. Element (row, column) is columns[column][row].
// Default-constructs to identity.
struct Mat4 {
    std::array<Vec4, 4> columns;

    constexpr Mat4() noexcept
        : columns{Vec4{1.0f, 0.0f, 0.0f, 0.0f}, Vec4{0.0f, 1.0f, 0.0f, 0.0f},
                  Vec4{0.0f, 0.0f, 1.0f, 0.0f}, Vec4{0.0f, 0.0f, 0.0f, 1.0f}} {}

    constexpr Mat4(const Vec4& column_0, const Vec4& column_1, const Vec4& column_2,
                   const Vec4& column_3) noexcept
        : columns{column_0, column_1, column_2, column_3} {}

    constexpr Vec4& operator[](std::size_t column) noexcept {
        return columns[column];
    }

    [[nodiscard]] constexpr const Vec4& operator[](std::size_t column) const noexcept {
        return columns[column];
    }

    [[nodiscard]] static Mat4 translation(const Vec3& offset) noexcept {
        Mat4 matrix;
        matrix.columns[3] = Vec4{offset, 1.0f};
        return matrix;
    }

    [[nodiscard]] static Mat4 scale(const Vec3& factors) noexcept {
        Mat4 matrix;
        matrix.columns[0].x = factors.x;
        matrix.columns[1].y = factors.y;
        matrix.columns[2].z = factors.z;
        return matrix;
    }

    [[nodiscard]] static Mat4 scale(float factor) noexcept {
        return scale(Vec3{factor, factor, factor});
    }

    [[nodiscard]] static Mat4 rotation_x(float radians) noexcept {
        const float cosine = std::cos(radians);
        const float sine = std::sin(radians);
        Mat4 matrix;
        matrix.columns[1] = Vec4{0.0f, cosine, sine, 0.0f};
        matrix.columns[2] = Vec4{0.0f, -sine, cosine, 0.0f};
        return matrix;
    }

    [[nodiscard]] static Mat4 rotation_y(float radians) noexcept {
        const float cosine = std::cos(radians);
        const float sine = std::sin(radians);
        Mat4 matrix;
        matrix.columns[0] = Vec4{cosine, 0.0f, -sine, 0.0f};
        matrix.columns[2] = Vec4{sine, 0.0f, cosine, 0.0f};
        return matrix;
    }

    [[nodiscard]] static Mat4 rotation_z(float radians) noexcept {
        const float cosine = std::cos(radians);
        const float sine = std::sin(radians);
        Mat4 matrix;
        matrix.columns[0] = Vec4{cosine, sine, 0.0f, 0.0f};
        matrix.columns[1] = Vec4{-sine, cosine, 0.0f, 0.0f};
        return matrix;
    }

    [[nodiscard]] Vec4 operator*(const Vec4& vector) const noexcept {
        return columns[0] * vector.x + columns[1] * vector.y + columns[2] * vector.z +
               columns[3] * vector.w;
    }

    // Matrix product: (a * b) applies b to a vector first, then a.
    [[nodiscard]] Mat4 operator*(const Mat4& rhs) const noexcept {
        Mat4 result;
        for (std::size_t column = 0; column < columns.size(); ++column) {
            result.columns[column] = (*this) * rhs.columns[column];
        }
        return result;
    }

    // Transforms a position, including translation; the matrix must be
    // affine. Use operator* with a Vec4 when a perspective divide is needed.
    [[nodiscard]] Vec3 transform_point(const Vec3& point) const noexcept {
        return ((*this) * Vec4{point, 1.0f}).xyz();
    }

    // Transforms a direction, ignoring translation.
    [[nodiscard]] Vec3 transform_direction(const Vec3& direction) const noexcept {
        return ((*this) * Vec4{direction, 0.0f}).xyz();
    }

    // Inverts an affine matrix (the bottom row is [0, 0, 0, 1]). A singular
    // matrix returns identity rather than a matrix full of infinities.
    [[nodiscard]] Mat4 inverse_affine() const noexcept {
        const Vec3 column_0 = columns[0].xyz();
        const Vec3 column_1 = columns[1].xyz();
        const Vec3 column_2 = columns[2].xyz();
        const Vec3 cross_1_2 = cross(column_1, column_2);
        const float determinant = dot(column_0, cross_1_2);
        if (std::abs(determinant) < 1e-12F) {
            return {};
        }
        const float inverse_determinant = 1.0F / determinant;
        // The adjugate rows are the cross products; when stored column-major
        // their components become the inverse's columns.
        const Vec3 row_0 = cross_1_2 * inverse_determinant;
        const Vec3 row_1 = cross(column_2, column_0) * inverse_determinant;
        const Vec3 row_2 = cross(column_0, column_1) * inverse_determinant;
        const Vec3 inverse_0{row_0.x, row_1.x, row_2.x};
        const Vec3 inverse_1{row_0.y, row_1.y, row_2.y};
        const Vec3 inverse_2{row_0.z, row_1.z, row_2.z};
        const Vec3 translation = columns[3].xyz();
        const Vec3 inverse_translation{
            -(inverse_0.x * translation.x + inverse_1.x * translation.y +
              inverse_2.x * translation.z),
            -(inverse_0.y * translation.x + inverse_1.y * translation.y +
              inverse_2.y * translation.z),
            -(inverse_0.z * translation.x + inverse_1.z * translation.y +
              inverse_2.z * translation.z),
        };
        return Mat4{Vec4{inverse_0, 0.0f}, Vec4{inverse_1, 0.0f}, Vec4{inverse_2, 0.0f},
                    Vec4{inverse_translation, 1.0f}};
    }
};

// A rotation quaternion (x, y, z, w) with the scalar part in w.
// Default-constructs to identity. A composition (a * b) rotates by b first,
// then by a, matching Mat4 multiplication.
struct Quat {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;

    constexpr Quat() noexcept = default;
    constexpr Quat(float x_value, float y_value, float z_value, float w_value) noexcept
        : x(x_value), y(y_value), z(z_value), w(w_value) {}

    // The axis does not need to be normalized; it is normalized here. A zero
    // axis yields the identity rotation.
    [[nodiscard]] static Quat from_axis_angle(const Vec3& axis, float radians) noexcept {
        const float axis_length = axis.length();
        if (axis_length == 0.0f) {
            return {};
        }
        const float half_angle = radians * 0.5f;
        const float scale = std::sin(half_angle) / axis_length;
        return {axis.x * scale, axis.y * scale, axis.z * scale, std::cos(half_angle)};
    }

    // Hamilton product; applies rhs first, then *this.
    [[nodiscard]] constexpr Quat operator*(const Quat& rhs) const noexcept {
        return {w * rhs.x + x * rhs.w + y * rhs.z - z * rhs.y,
                w * rhs.y - x * rhs.z + y * rhs.w + z * rhs.x,
                w * rhs.z + x * rhs.y - y * rhs.x + z * rhs.w,
                w * rhs.w - x * rhs.x - y * rhs.y - z * rhs.z};
    }

    // Intended for unit quaternions.
    [[nodiscard]] Vec3 rotate(const Vec3& vector) const noexcept {
        const Vec3 imaginary{x, y, z};
        const Vec3 twice_cross = cross(imaginary, vector) * 2.0f;
        return vector + twice_cross * w + cross(imaginary, twice_cross);
    }

    // For a unit quaternion the conjugate is the inverse rotation.
    [[nodiscard]] constexpr Quat conjugate() const noexcept {
        return {-x, -y, -z, w};
    }

    [[nodiscard]] constexpr float length_squared() const noexcept {
        return x * x + y * y + z * z + w * w;
    }

    [[nodiscard]] float length() const noexcept {
        return std::sqrt(length_squared());
    }

    // A zero quaternion normalizes to the identity rotation.
    [[nodiscard]] Quat normalized() const noexcept {
        const float magnitude = length();
        if (magnitude == 0.0f) {
            return {};
        }
        return {x / magnitude, y / magnitude, z / magnitude, w / magnitude};
    }

    // Matrix form for a unit quaternion, using the same column-vector
    // convention as Mat4.
    [[nodiscard]] Mat4 to_matrix() const noexcept {
        const float xx = x * x;
        const float yy = y * y;
        const float zz = z * z;
        const float xy = x * y;
        const float xz = x * z;
        const float yz = y * z;
        const float wx = w * x;
        const float wy = w * y;
        const float wz = w * z;
        return Mat4{
            Vec4{1.0f - 2.0f * (yy + zz), 2.0f * (xy + wz), 2.0f * (xz - wy), 0.0f},
            Vec4{2.0f * (xy - wz), 1.0f - 2.0f * (xx + zz), 2.0f * (yz + wx), 0.0f},
            Vec4{2.0f * (xz + wy), 2.0f * (yz - wx), 1.0f - 2.0f * (xx + yy), 0.0f},
            Vec4{0.0f, 0.0f, 0.0f, 1.0f},
        };
    }
};

// Position, rotation, and scale of a node or camera. Applies scale first,
// then rotation, then translation, so its matrix is T * R * S.
// Default-constructs to identity.
struct Transform {
    Vec3 translation{};
    Quat rotation{};
    Vec3 scale{1.0f, 1.0f, 1.0f};

    [[nodiscard]] Mat4 matrix() const noexcept {
        return Mat4::translation(translation) * rotation.to_matrix() * Mat4::scale(scale);
    }

    [[nodiscard]] Vec3 transform_point(const Vec3& point) const noexcept {
        const Vec3 scaled{scale.x * point.x, scale.y * point.y, scale.z * point.z};
        return translation + rotation.rotate(scaled);
    }

    // Composes a parent transform with a child: the child is applied first.
    // This is exact for translation and rotation composition. T * R * S cannot
    // represent a non-uniform parent scale combined with a rotated child, so
    // for that case the component-wise scale is kept and the result is an
    // approximation of matrix multiplication.
    [[nodiscard]] Transform operator*(const Transform& child) const noexcept {
        Transform result;
        result.rotation = rotation * child.rotation;
        result.scale = {scale.x * child.scale.x, scale.y * child.scale.y, scale.z * child.scale.z};
        const Vec3 scaled_translation{scale.x * child.translation.x, scale.y * child.translation.y,
                                      scale.z * child.translation.z};
        result.translation = translation + rotation.rotate(scaled_translation);
        return result;
    }
};

// Builds a world-to-view matrix for a camera at `eye` looking at `target`.
// `up` orients the camera's roll and must not be parallel to the view
// direction; `eye` and `target` must differ. The camera looks down -Z.
[[nodiscard]] inline Mat4 look_at(const Vec3& eye, const Vec3& target, const Vec3& up) noexcept {
    const Vec3 forward = (target - eye).normalized();
    const Vec3 right = cross(forward, up).normalized();
    const Vec3 camera_up = cross(right, forward);
    return Mat4{
        Vec4{right.x, camera_up.x, -forward.x, 0.0f},
        Vec4{right.y, camera_up.y, -forward.y, 0.0f},
        Vec4{right.z, camera_up.z, -forward.z, 0.0f},
        Vec4{-dot(right, eye), -dot(camera_up, eye), dot(forward, eye), 1.0f},
    };
}

// Right-handed perspective projection. `fov_y_radians` is the vertical field
// of view; near_plane and far_plane are positive view-space distances. Maps
// view-space depth [-near, -far] to clip-space [0, 1] and leaves +Y up.
[[nodiscard]] inline Mat4 perspective(float fov_y_radians, float aspect, float near_plane,
                                      float far_plane) noexcept {
    const float focal = 1.0f / std::tan(fov_y_radians * 0.5f);
    const float depth = near_plane - far_plane;
    return Mat4{
        Vec4{focal / aspect, 0.0f, 0.0f, 0.0f},
        Vec4{0.0f, focal, 0.0f, 0.0f},
        Vec4{0.0f, 0.0f, far_plane / depth, -1.0f},
        Vec4{0.0f, 0.0f, near_plane * far_plane / depth, 0.0f},
    };
}

// Right-handed orthographic projection. near_plane and far_plane are positive
// view-space distances. Maps [left, right] x [bottom, top] and view-space
// depth [-near, -far] to the [-1, 1] x [-1, 1] x [0, 1] clip volume, leaving
// +Y up.
[[nodiscard]] inline Mat4 orthographic(float left, float right, float bottom, float top,
                                       float near_plane, float far_plane) noexcept {
    const float width = right - left;
    const float height = top - bottom;
    const float depth = near_plane - far_plane;
    return Mat4{
        Vec4{2.0f / width, 0.0f, 0.0f, 0.0f},
        Vec4{0.0f, 2.0f / height, 0.0f, 0.0f},
        Vec4{0.0f, 0.0f, 1.0f / depth, 0.0f},
        Vec4{-(right + left) / width, -(top + bottom) / height, near_plane / depth, 1.0f},
    };
}

}  // namespace aurora
