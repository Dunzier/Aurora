#include "scene_lights.hpp"

#include <cstddef>
#include <string>
#include <utility>

#include "harness.hpp"

AURORA_TEST(scene_view_lights_cap_at_eight_and_keep_the_first_shadow_light) {
    aurora::asset::LoadedScene scene;
    for (int index = 0; index < 10; ++index) {
        aurora::asset::LoadedNode node;
        node.name = "light " + std::to_string(index);
        node.has_light = true;
        node.light.cast_shadows = index == 2 || index == 7;
        scene.nodes.push_back(std::move(node));
    }

    const aurora::detail::ViewLights view = aurora::detail::collect_view_lights(scene);
    CHECK_EQ(view.light_nodes.size(), std::size_t{8});
    if (view.light_nodes.size() == 8) {
        CHECK_EQ(view.light_nodes[0], 0);
        CHECK_EQ(view.light_nodes[7], 7);
    }
    CHECK_EQ(view.shadow_light, 2);
    CHECK_EQ(view.warnings.size(), std::size_t{3});

    bool extra_light_warning = false;
    bool extra_shadow_light_warning = false;
    for (const std::string& warning : view.warnings) {
        extra_light_warning = extra_light_warning || warning.find("at most 8") != std::string::npos;
        extra_shadow_light_warning =
            extra_shadow_light_warning || warning.find("first shadow-casting") != std::string::npos;
    }
    CHECK(extra_light_warning);
    CHECK(extra_shadow_light_warning);
}
