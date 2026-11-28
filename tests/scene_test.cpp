#include <aurora/engine.hpp>
#include <aurora/scene.hpp>

#include <filesystem>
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
