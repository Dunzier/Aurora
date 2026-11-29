#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>

#include "asset/loader.hpp"

namespace aurora::detail {

struct SceneData {
    asset::LoadedScene data;
    // The linear scale applied to the scene image before tone mapping.
    float exposure = 1.0F;
    // The Scene's current Environment, or 0 when none is attached. Environment
    // IDs come from a process-wide counter, so a replaced Environment's handle
    // never matches again.
    std::uint64_t environment = 0;
    // The scale applied to image-based light and the Skybox.
    float environment_intensity = 1.0F;
    // The Environment's rotation about +Y in radians.
    float environment_rotation = 0.0F;
    // The scale applied to the bloom tone mapping adds before exposure.
    float bloom_intensity = 0.0F;
};

// Owns the CPU side of every scene. Scene IDs come from one process-wide
// counter, so they are unique across engines and never reused, including
// across shutdown. Node and mesh handles pack the owning scene ID into their
// high 32 bits so a handle can be validated against the scene that owns it,
// and a handle issued by another engine never aliases a local scene.
class SceneStore {
public:
    static constexpr std::uint64_t kMaxSceneId = 0xFFFFFFFFULL;

    [[nodiscard]] static constexpr std::uint64_t encode_node(std::uint64_t scene_id,
                                                             std::size_t index) noexcept {
        return (scene_id << 32U) | (static_cast<std::uint64_t>(index) + 1U);
    }

    [[nodiscard]] static constexpr std::uint64_t encode_mesh(std::uint64_t scene_id,
                                                             std::size_t index) noexcept {
        return (scene_id << 32U) | static_cast<std::uint64_t>(index);
    }

    [[nodiscard]] static constexpr std::uint64_t scene_of(std::uint64_t handle) noexcept {
        return handle >> 32U;
    }

    // The node index encoded in a node handle, or kInvalidIndex when the low
    // word is zero (an invalid or foreign handle).
    static constexpr std::size_t kInvalidIndex = static_cast<std::size_t>(-1);

    [[nodiscard]] static constexpr std::size_t node_of(std::uint64_t handle) noexcept {
        const std::uint64_t low = handle & 0xFFFFFFFFULL;
        return low == 0 ? kInvalidIndex : static_cast<std::size_t>(low - 1U);
    }

    [[nodiscard]] static constexpr std::size_t mesh_of(std::uint64_t handle) noexcept {
        return static_cast<std::size_t>(handle & 0xFFFFFFFFULL);
    }

    // Allocates a process-unique scene ID and stores an empty scene. Returns
    // false when the ID space is exhausted, which cannot happen in practice.
    [[nodiscard]] bool create(std::uint64_t& id, std::string& error);

    // Allocates a process-unique Environment ID. IDs are never reused, so a
    // replaced Environment's handle stays stale. Returns 0 only after the
    // 64-bit ID space is exhausted, which cannot happen in practice.
    [[nodiscard]] static std::uint64_t create_environment_id() noexcept;

    void erase(std::uint64_t id) noexcept;
    [[nodiscard]] bool exists(std::uint64_t id) const noexcept;

    [[nodiscard]] SceneData* find(std::uint64_t id) noexcept;
    [[nodiscard]] const SceneData* find(std::uint64_t id) const noexcept;

    // Invokes `function` with each stored scene ID. Iterating the map directly
    // keeps the noexcept shutdown path allocation-free.
    template <typename Function> void for_each_id(Function function) const {
        for (const auto& entry : scenes_) {
            function(entry.first);
        }
    }

    // Empties the store without resetting the ID counter.
    void clear() noexcept;

private:
    std::unordered_map<std::uint64_t, SceneData> scenes_;
};

}  // namespace aurora::detail
