#include <aurora/engine.hpp>
#include <aurora/scene.hpp>

#include <filesystem>
#include <limits>
#include <string>
#include <vector>

#include "harness.hpp"

namespace {

std::filesystem::path assets_dir() {
    return std::filesystem::path(AURORA_ASSETS_DIR);
}

std::filesystem::path fixtures_dir() {
    return std::filesystem::path(AURORA_TEST_FIXTURES_DIR);
}

// An engine with no GPU path. It reports itself initialized so the base class
// scene loader and hierarchy API can be exercised headlessly.
class HeadlessEngine final : public aurora::Engine {
public:
    aurora::EngineStatus initialize(const aurora::EngineDesc&, std::string& error) override {
        error.clear();
        initialized_ = true;
        return aurora::EngineStatus::Ok;
    }

    aurora::EngineStatus render_frame(std::string& error) override {
        error.clear();
        return aurora::EngineStatus::Ok;
    }

    aurora::EngineStatus resize(aurora::WindowSize, std::string& error) override {
        error.clear();
        return aurora::EngineStatus::Ok;
    }

    [[nodiscard]] const aurora::DeviceInfo& device() const noexcept override {
        static const aurora::DeviceInfo info{.name = "headless"};
        return info;
    }

private:
    [[nodiscard]] bool is_initialized() const noexcept override {
        return initialized_;
    }

    void shutdown_impl() noexcept override {
        initialized_ = false;
    }

    bool initialized_ = false;
};

}  // namespace

AURORA_TEST(scene_handles_are_created_validated_and_destroyed) {
    std::string error;
    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        return;
    }

    aurora::SceneHandle scene;
    CHECK(engine->create_scene(scene, error) == aurora::EngineStatus::Ok);
    CHECK(scene);

    aurora::SceneHandle other;
    CHECK(engine->create_scene(other, error) == aurora::EngineStatus::Ok);
    CHECK(other);
    CHECK(other != scene);

    aurora::NodeHandle root;
    CHECK(engine->create_node(scene, {}, root, error) == aurora::EngineStatus::Ok);
    CHECK(root);

    aurora::NodeHandle child;
    CHECK(engine->create_node(scene, root, child, error) == aurora::EngineStatus::Ok);
    CHECK(child);
    CHECK(child != root);

    CHECK(engine->set_node_transform(scene, root, aurora::Transform{}, error) ==
          aurora::EngineStatus::Ok);
    CHECK(!engine->active_camera(scene));
    CHECK(engine->meshes(scene).empty());

    aurora::NodeHandle grandchild;
    CHECK(engine->create_node(scene, child, grandchild, error) == aurora::EngineStatus::Ok);

    aurora::NodeHandle foreign;
    CHECK(engine->create_node(other, {}, foreign, error) == aurora::EngineStatus::Ok);
    error.clear();
    aurora::NodeHandle rejected;
    CHECK(engine->create_node(scene, foreign, rejected, error) ==
          aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());
    CHECK(!rejected);

    CHECK(engine->destroy_scene(scene, error) == aurora::EngineStatus::Ok);
    error.clear();
    CHECK(engine->destroy_scene(scene, error) == aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());
    CHECK(engine->create_node(scene, {}, rejected, error) == aurora::EngineStatus::InvalidArgument);

    engine->shutdown();
    error.clear();
    CHECK(engine->meshes(other).empty());
    CHECK(engine->create_node(other, {}, rejected, error) == aurora::EngineStatus::InvalidArgument);

    aurora::SceneHandle fresh;
    CHECK(engine->create_scene(fresh, error) == aurora::EngineStatus::Ok);
    CHECK(fresh);
    CHECK(fresh != scene);
    CHECK(fresh != other);
}

AURORA_TEST(scene_load_and_render_require_initialize) {
    std::string error;
    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        return;
    }

    aurora::SceneHandle scene;
    error = "stale";
    CHECK(engine->load_scene((assets_dir() / "Triangle/glTF/Triangle.gltf").string(), scene,
                             error) == aurora::EngineStatus::NotInitialized);
    CHECK(!error.empty());
    CHECK(!scene);

    error = "stale";
    CHECK(engine->render_scene({}, error) == aurora::EngineStatus::NotInitialized);
    CHECK(!error.empty());

    error = "stale";
    CHECK(engine->load_scene("", scene, error) == aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());
}

AURORA_TEST(scene_loads_assets_and_enumerates_meshes_headlessly) {
    HeadlessEngine engine;
    std::string error;
    const aurora::EngineDesc desc{};
    CHECK(engine.initialize(desc, error) == aurora::EngineStatus::Ok);

    aurora::SceneHandle scene;
    CHECK(engine.load_scene((assets_dir() / "Triangle/glTF/Triangle.gltf").string(), scene,
                            error) == aurora::EngineStatus::Ok);

    const std::vector<aurora::MeshHandle> meshes = engine.meshes(scene);
    CHECK_EQ(meshes.size(), std::size_t{1});

    const aurora::NodeHandle camera = engine.active_camera(scene);
    CHECK(camera);

    aurora::NodeHandle node;
    CHECK(engine.create_node(scene, {}, node, error) == aurora::EngineStatus::Ok);
    CHECK(engine.attach_mesh(scene, node, meshes[0], error) == aurora::EngineStatus::Ok);
    CHECK(engine.attach_mesh(scene, node, aurora::MeshHandle{}, error) ==
          aurora::EngineStatus::InvalidArgument);
    CHECK(engine.attach_mesh(scene, aurora::NodeHandle{}, meshes[0], error) ==
          aurora::EngineStatus::InvalidArgument);

    aurora::SceneHandle other;
    CHECK(engine.create_scene(other, error) == aurora::EngineStatus::Ok);
    CHECK(engine.attach_mesh(other, node, meshes[0], error) ==
          aurora::EngineStatus::InvalidArgument);

    CHECK(engine.destroy_scene(scene, error) == aurora::EngineStatus::Ok);
    CHECK(engine.meshes(scene).empty());
    CHECK(!engine.active_camera(scene));
    CHECK(engine.attach_mesh(other, node, meshes[0], error) ==
          aurora::EngineStatus::InvalidArgument);
}

AURORA_TEST(scene_load_distinguishes_io_from_asset_failures) {
    HeadlessEngine engine;
    std::string error;
    CHECK(engine.initialize({}, error) == aurora::EngineStatus::Ok);

    aurora::SceneHandle scene;
    error = "stale";
    CHECK(engine.load_scene((assets_dir() / "does-not-exist.glb").string(), scene, error) ==
          aurora::EngineStatus::IoError);
    CHECK(error.find("cannot load scene") != std::string::npos);
    CHECK(!scene);

    error = "stale";
    CHECK(engine.load_scene((fixtures_dir() / "pngsuite/basn2c08.png").string(), scene, error) ==
          aurora::EngineStatus::AssetError);
    CHECK(!error.empty());
    CHECK(!scene);
}

AURORA_TEST(scene_shutdown_releases_loaded_scenes) {
    HeadlessEngine engine;
    std::string error;
    CHECK(engine.initialize({}, error) == aurora::EngineStatus::Ok);
    aurora::SceneHandle scene;
    CHECK(engine.load_scene((assets_dir() / "SimpleTexture/glTF/SimpleTexture.gltf").string(),
                            scene, error) == aurora::EngineStatus::Ok);
    const std::vector<aurora::MeshHandle> meshes = engine.meshes(scene);
    CHECK_EQ(meshes.size(), std::size_t{1});

    engine.shutdown();
    CHECK(engine.meshes(scene).empty());
    CHECK(!engine.active_camera(scene));
    CHECK(engine.load_scene("assets/Triangle/glTF/Triangle.gltf", scene, error) ==
          aurora::EngineStatus::NotInitialized);
}

AURORA_TEST(engine_status_names_cover_scene_failures) {
    CHECK_STR_EQ(aurora::to_string(aurora::EngineStatus::IoError), "I/O error");
    CHECK_STR_EQ(aurora::to_string(aurora::EngineStatus::AssetError), "asset error");
}

AURORA_TEST(scene_lights_are_set_replaced_cleared_and_enumerated) {
    HeadlessEngine engine;
    std::string error;
    aurora::SceneHandle scene;
    CHECK(engine.create_scene(scene, error) == aurora::EngineStatus::Ok);
    aurora::NodeHandle first;
    aurora::NodeHandle second;
    aurora::NodeHandle third;
    CHECK(engine.create_node(scene, {}, first, error) == aurora::EngineStatus::Ok);
    CHECK(engine.create_node(scene, {}, second, error) == aurora::EngineStatus::Ok);
    CHECK(engine.create_node(scene, {}, third, error) == aurora::EngineStatus::Ok);

    aurora::DirectionalLight light;
    light.color = {1.0f, 0.5f, 0.25f};
    light.intensity = 2.0f;
    light.cast_shadows = true;
    CHECK(engine.set_node_light(scene, second, light, error) == aurora::EngineStatus::Ok);
    CHECK_STR_EQ(error, "");
    std::vector<aurora::NodeHandle> lights = engine.lights(scene);
    CHECK_EQ(lights.size(), std::size_t{1});
    if (!lights.empty()) {
        CHECK(lights[0] == second);
    }

    // Replacing the component leaves exactly one light on the node.
    light.intensity = 3.0f;
    light.cast_shadows = false;
    CHECK(engine.set_node_light(scene, second, light, error) == aurora::EngineStatus::Ok);
    CHECK_EQ(engine.lights(scene).size(), std::size_t{1});

    // Enumeration follows node order, not the order the lights were set.
    CHECK(engine.set_node_light(scene, third, light, error) == aurora::EngineStatus::Ok);
    CHECK(engine.set_node_light(scene, first, light, error) == aurora::EngineStatus::Ok);
    lights = engine.lights(scene);
    CHECK_EQ(lights.size(), std::size_t{3});
    if (lights.size() == 3) {
        CHECK(lights[0] == first);
        CHECK(lights[1] == second);
        CHECK(lights[2] == third);
    }

    CHECK(engine.clear_node_light(scene, second, error) == aurora::EngineStatus::Ok);
    CHECK_STR_EQ(error, "");
    CHECK_EQ(engine.lights(scene).size(), std::size_t{2});
    // Clearing a valid node without a light is not an error.
    CHECK(engine.clear_node_light(scene, second, error) == aurora::EngineStatus::Ok);
    CHECK_STR_EQ(error, "");
}

AURORA_TEST(scene_lights_work_before_initialize) {
    HeadlessEngine engine;
    std::string error;
    aurora::SceneHandle scene;
    CHECK(engine.create_scene(scene, error) == aurora::EngineStatus::Ok);
    aurora::NodeHandle node;
    CHECK(engine.create_node(scene, {}, node, error) == aurora::EngineStatus::Ok);

    CHECK(engine.set_node_light(scene, node, aurora::DirectionalLight{}, error) ==
          aurora::EngineStatus::Ok);
    CHECK_EQ(engine.lights(scene).size(), std::size_t{1});
    CHECK(engine.clear_node_light(scene, node, error) == aurora::EngineStatus::Ok);
    CHECK(engine.lights(scene).empty());
}

AURORA_TEST(scene_lights_reject_invalid_handles_and_intensity) {
    HeadlessEngine engine;
    std::string error;
    aurora::SceneHandle scene;
    aurora::SceneHandle other;
    CHECK(engine.create_scene(scene, error) == aurora::EngineStatus::Ok);
    CHECK(engine.create_scene(other, error) == aurora::EngineStatus::Ok);
    aurora::NodeHandle node;
    aurora::NodeHandle foreign;
    CHECK(engine.create_node(scene, {}, node, error) == aurora::EngineStatus::Ok);
    CHECK(engine.create_node(other, {}, foreign, error) == aurora::EngineStatus::Ok);
    const aurora::DirectionalLight light;

    CHECK(engine.set_node_light({}, node, light, error) == aurora::EngineStatus::InvalidArgument);
    CHECK(error.find("invalid scene handle") != std::string::npos);
    error.clear();
    CHECK(engine.set_node_light(scene, foreign, light, error) ==
          aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());
    error.clear();
    CHECK(engine.clear_node_light(scene, foreign, error) == aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());

    error.clear();
    aurora::DirectionalLight negative;
    negative.intensity = -1.0f;
    CHECK(engine.set_node_light(scene, node, negative, error) ==
          aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());
    error.clear();
    aurora::DirectionalLight not_finite;
    not_finite.intensity = std::numeric_limits<float>::quiet_NaN();
    CHECK(engine.set_node_light(scene, node, not_finite, error) ==
          aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());

    // A handle from a destroyed scene is stale.
    aurora::SceneHandle doomed;
    aurora::NodeHandle stale;
    CHECK(engine.create_scene(doomed, error) == aurora::EngineStatus::Ok);
    CHECK(engine.create_node(doomed, {}, stale, error) == aurora::EngineStatus::Ok);
    CHECK(engine.destroy_scene(doomed, error) == aurora::EngineStatus::Ok);
    error.clear();
    CHECK(engine.set_node_light(doomed, stale, light, error) ==
          aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());
    CHECK(engine.clear_node_light(doomed, stale, error) == aurora::EngineStatus::InvalidArgument);
}

AURORA_TEST(scene_exposure_is_set_and_validated_without_a_device) {
    HeadlessEngine engine;
    std::string error;
    aurora::SceneHandle scene;
    CHECK(engine.create_scene(scene, error) == aurora::EngineStatus::Ok);

    // Exposure is scene-level CPU state, so it is legal before initialize.
    CHECK(engine.set_scene_exposure(scene, 2.0f, error) == aurora::EngineStatus::Ok);
    CHECK_STR_EQ(error, "");
    CHECK(engine.set_scene_exposure(scene, 0.5f, error) == aurora::EngineStatus::Ok);

    error.clear();
    CHECK(engine.set_scene_exposure(scene, 0.0f, error) == aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());
    error.clear();
    CHECK(engine.set_scene_exposure(scene, -1.0f, error) == aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());
    error.clear();
    CHECK(engine.set_scene_exposure(scene, std::numeric_limits<float>::quiet_NaN(), error) ==
          aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());
    error.clear();
    CHECK(engine.set_scene_exposure(scene, std::numeric_limits<float>::infinity(), error) ==
          aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());

    // A default handle and a handle issued by another engine are invalid. Scene
    // IDs come from one process-wide counter, so a foreign handle never
    // aliases a local scene.
    error.clear();
    CHECK(engine.set_scene_exposure({}, 1.0f, error) == aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());
    HeadlessEngine other;
    aurora::SceneHandle foreign;
    CHECK(other.create_scene(foreign, error) == aurora::EngineStatus::Ok);
    error.clear();
    CHECK(engine.set_scene_exposure(foreign, 1.0f, error) == aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());

    // A destroyed scene's handle is stale.
    CHECK(engine.destroy_scene(scene, error) == aurora::EngineStatus::Ok);
    error.clear();
    CHECK(engine.set_scene_exposure(scene, 1.0f, error) == aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());
}

AURORA_TEST(loaded_assets_without_lights_expose_one_synthesized_key_light) {
    HeadlessEngine engine;
    std::string error;
    CHECK(engine.initialize({}, error) == aurora::EngineStatus::Ok);
    aurora::SceneHandle scene;
    CHECK(engine.load_scene((assets_dir() / "Triangle/glTF/Triangle.gltf").string(), scene,
                            error) == aurora::EngineStatus::Ok);

    const std::vector<aurora::NodeHandle> lights = engine.lights(scene);
    CHECK_EQ(lights.size(), std::size_t{1});
    if (lights.size() == 1) {
        // The key light is an ordinary component, so hosts can replace or
        // remove it.
        aurora::DirectionalLight replacement;
        replacement.intensity = 5.0f;
        CHECK(engine.set_node_light(scene, lights[0], replacement, error) ==
              aurora::EngineStatus::Ok);
        CHECK_EQ(engine.lights(scene).size(), std::size_t{1});
        CHECK(engine.clear_node_light(scene, lights[0], error) == aurora::EngineStatus::Ok);
        CHECK(engine.lights(scene).empty());
    }
}
