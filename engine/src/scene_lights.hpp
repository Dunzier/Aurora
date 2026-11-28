#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "asset/loader.hpp"

namespace aurora::detail {

// The directional lights one view can carry: at most eight in node order and
// at most one shadow caster, the first flagged in node order. Extras and
// additional shadow casters are reported in `warnings` and ignored.
struct ViewLights {
    static constexpr std::size_t kMaxDirectionalLights = 8;

    std::vector<int> light_nodes;  // indices into LoadedScene::nodes
    int shadow_light = -1;         // the first shadow-casting light, in node order
    std::vector<std::string> warnings;
};

[[nodiscard]] ViewLights collect_view_lights(const asset::LoadedScene& scene);

}  // namespace aurora::detail
