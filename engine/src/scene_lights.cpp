#include "scene_lights.hpp"

namespace aurora::detail {
namespace {

std::string node_label(const asset::LoadedNode& node, std::size_t index) {
    if (node.name.empty()) {
        return "node " + std::to_string(index);
    }
    return "'" + node.name + "'";
}

}  // namespace

ViewLights collect_view_lights(const asset::LoadedScene& scene) {
    ViewLights view;
    bool have_shadow_light = false;
    for (std::size_t index = 0; index < scene.nodes.size(); ++index) {
        const asset::LoadedNode& node = scene.nodes[index];
        if (!node.has_light) {
            continue;
        }
        if (view.light_nodes.size() >= ViewLights::kMaxDirectionalLights) {
            view.warnings.push_back("directional light on " + node_label(node, index) +
                                    " is ignored: a view carries at most " +
                                    std::to_string(ViewLights::kMaxDirectionalLights) +
                                    " directional lights");
            continue;
        }
        view.light_nodes.push_back(static_cast<int>(index));
        if (!node.light.cast_shadows) {
            continue;
        }
        if (!have_shadow_light) {
            view.shadow_light = static_cast<int>(index);
            have_shadow_light = true;
        } else {
            view.warnings.push_back("directional light on " + node_label(node, index) +
                                    " does not cast shadows: the first shadow-casting light in "
                                    "node order wins");
        }
    }
    return view;
}

}  // namespace aurora::detail
