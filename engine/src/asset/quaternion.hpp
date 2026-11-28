#pragma once

#include <aurora/math.hpp>

#include <cmath>

namespace aurora::asset {

// Converts an orthonormal rotation matrix, given as its three column vectors,
// into a unit quaternion. The input columns need not be perfectly normalized;
// the result is normalized before it is returned.
[[nodiscard]] inline Quat quaternion_from_columns(const Vec3& x, const Vec3& y,
                                                  const Vec3& z) noexcept {
    const double m00 = x.x;
    const double m01 = y.x;
    const double m02 = z.x;
    const double m10 = x.y;
    const double m11 = y.y;
    const double m12 = z.y;
    const double m20 = x.z;
    const double m21 = y.z;
    const double m22 = z.z;
    const double trace = m00 + m11 + m22;
    double qx = 0.0;
    double qy = 0.0;
    double qz = 0.0;
    double qw = 1.0;
    if (trace > 0.0) {
        const double scale = std::sqrt(trace + 1.0) * 2.0;
        qw = 0.25 * scale;
        qx = (m21 - m12) / scale;
        qy = (m02 - m20) / scale;
        qz = (m10 - m01) / scale;
    } else if (m00 > m11 && m00 > m22) {
        const double scale = std::sqrt(1.0 + m00 - m11 - m22) * 2.0;
        qw = (m21 - m12) / scale;
        qx = 0.25 * scale;
        qy = (m01 + m10) / scale;
        qz = (m02 + m20) / scale;
    } else if (m11 > m22) {
        const double scale = std::sqrt(1.0 + m11 - m00 - m22) * 2.0;
        qw = (m02 - m20) / scale;
        qx = (m01 + m10) / scale;
        qy = 0.25 * scale;
        qz = (m12 + m21) / scale;
    } else {
        const double scale = std::sqrt(1.0 + m22 - m00 - m11) * 2.0;
        qw = (m10 - m01) / scale;
        qx = (m02 + m20) / scale;
        qy = (m12 + m21) / scale;
        qz = 0.25 * scale;
    }
    const double length = std::sqrt(qx * qx + qy * qy + qz * qz + qw * qw);
    if (length < 1e-12) {
        return {};
    }
    return Quat{static_cast<float>(qx / length), static_cast<float>(qy / length),
                static_cast<float>(qz / length), static_cast<float>(qw / length)};
}

}  // namespace aurora::asset
