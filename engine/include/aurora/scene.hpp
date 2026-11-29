#pragma once

#include <aurora/math.hpp>

#include <cstdint>

namespace aurora {

class Engine;

// A Directional light component attached to a Node. Direction is the Node's
// local -Z; the Node's scale is ignored. Colour is linear RGB and intensity is
// illuminance in lux.
struct DirectionalLight {
    Vec3 color{1.0f, 1.0f, 1.0f};
    float intensity = 1.0f;
    bool cast_shadows = false;
};

// Opaque references to engine-owned scene objects. Default-constructed handles
// are invalid; the only way to obtain a valid one is from the Engine. Scene IDs
// are never reused, and node and mesh handles encode their owning scene, so a
// handle becomes invalid when its scene is destroyed or the engine shuts down.
// An EnvironmentHandle becomes invalid when its Environment is replaced or
// cleared, and with its Scene.
class SceneHandle {
public:
    constexpr SceneHandle() noexcept = default;

    friend constexpr bool operator==(const SceneHandle&, const SceneHandle&) noexcept = default;
    [[nodiscard]] constexpr explicit operator bool() const noexcept {
        return value_ != 0;
    }

private:
    constexpr explicit SceneHandle(std::uint64_t value) noexcept : value_(value) {}

    std::uint64_t value_ = 0;

    friend class Engine;
};

class NodeHandle {
public:
    constexpr NodeHandle() noexcept = default;

    friend constexpr bool operator==(const NodeHandle&, const NodeHandle&) noexcept = default;
    [[nodiscard]] constexpr explicit operator bool() const noexcept {
        return value_ != 0;
    }

private:
    constexpr explicit NodeHandle(std::uint64_t value) noexcept : value_(value) {}

    std::uint64_t value_ = 0;

    friend class Engine;
};

class MeshHandle {
public:
    constexpr MeshHandle() noexcept = default;

    friend constexpr bool operator==(const MeshHandle&, const MeshHandle&) noexcept = default;
    [[nodiscard]] constexpr explicit operator bool() const noexcept {
        return value_ != 0;
    }

private:
    constexpr explicit MeshHandle(std::uint64_t value) noexcept : value_(value) {}

    std::uint64_t value_ = 0;

    friend class Engine;
};

class EnvironmentHandle {
public:
    constexpr EnvironmentHandle() noexcept = default;

    friend constexpr bool operator==(const EnvironmentHandle&,
                                     const EnvironmentHandle&) noexcept = default;
    [[nodiscard]] constexpr explicit operator bool() const noexcept {
        return value_ != 0;
    }

private:
    constexpr explicit EnvironmentHandle(std::uint64_t value) noexcept : value_(value) {}

    std::uint64_t value_ = 0;

    friend class Engine;
};

}  // namespace aurora
