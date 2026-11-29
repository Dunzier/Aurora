#include <aurora/engine.hpp>

#include <limits>
#include <string>
#include <vector>

#include "harness.hpp"

AURORA_TEST(engine_initialize_requires_a_native_window) {
    std::string error;
    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    CHECK_STR_EQ(error, "");
    if (engine == nullptr) {
        return;
    }

    const aurora::EngineStatus status = engine->initialize({}, error);

    CHECK(status == aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());
    CHECK(engine->device().name.empty());
    engine->shutdown();
}

AURORA_TEST(engine_initialize_rejects_a_window_from_another_platform) {
#if defined(_WIN32)
    constexpr aurora::NativeWindowKind foreign_kind = aurora::NativeWindowKind::X11;
#else
    constexpr aurora::NativeWindowKind foreign_kind = aurora::NativeWindowKind::Win32;
#endif

    std::string error;
    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        return;
    }

    const aurora::EngineStatus status = engine->initialize(
        {.window = {.kind = foreign_kind, .value = 1}, .size = {320, 240}}, error);

    CHECK(status == aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());
    CHECK(engine->device().name.empty());
    engine->shutdown();
}

#if defined(__linux__)
AURORA_TEST(engine_initialize_rejects_an_x11_handle_without_a_display_connection) {
    std::string error;
    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        return;
    }

    const aurora::EngineStatus status = engine->initialize(
        {.window = {.kind = aurora::NativeWindowKind::X11, .value = 1}, .size = {320, 240}}, error);

    CHECK(status == aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());
    CHECK(engine->device().name.empty());
    engine->shutdown();
}
#endif

AURORA_TEST(engine_frame_and_resize_require_initialize) {
    std::string error;
    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        return;
    }

    error = "stale";
    CHECK(engine->render_frame(error) == aurora::EngineStatus::NotInitialized);
    CHECK(!error.empty());

    error = "stale";
    CHECK(engine->resize({640, 480}, error) == aurora::EngineStatus::NotInitialized);
    CHECK(!error.empty());
    engine->shutdown();
}

AURORA_TEST(msaa_samples_are_validated_and_set_before_initialize) {
    std::string error;
    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    CHECK_STR_EQ(error, "");
    if (engine == nullptr) {
        return;
    }

    // The default sample count is 4, and the setter is CPU-side engine state,
    // so it works without a device.
    CHECK_EQ(engine->msaa_samples(), std::uint32_t{4});

    for (const std::uint32_t invalid : {0u, 3u, 5u, 16u}) {
        error = "stale";
        CHECK(engine->set_msaa_samples(invalid, error) == aurora::EngineStatus::InvalidArgument);
        CHECK(!error.empty());
        // A rejected value does not disturb the previous one.
        CHECK_EQ(engine->msaa_samples(), std::uint32_t{4});
    }

    for (const std::uint32_t valid : {8u, 2u, 4u, 1u}) {
        error = "stale";
        CHECK(engine->set_msaa_samples(valid, error) == aurora::EngineStatus::Ok);
        CHECK_STR_EQ(error, "");
        CHECK_EQ(engine->msaa_samples(), valid);
    }

    engine->shutdown();
}

AURORA_TEST(node_world_transforms_compose_parents_and_accept_world_writes) {
    std::string error;
    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        return;
    }

    aurora::SceneHandle scene;
    CHECK(engine->create_scene(scene, error) == aurora::EngineStatus::Ok);
    aurora::NodeHandle root;
    CHECK(engine->create_node(scene, {}, root, error) == aurora::EngineStatus::Ok);
    CHECK(engine->set_node_transform(scene, root,
                                     aurora::Transform{.translation = {1.0F, 0.0F, 0.0F}},
                                     error) == aurora::EngineStatus::Ok);
    aurora::NodeHandle child;
    CHECK(engine->create_node(scene, root, child, error) == aurora::EngineStatus::Ok);
    CHECK(engine->set_node_transform(scene, child,
                                     aurora::Transform{.translation = {0.0F, 2.0F, 0.0F}},
                                     error) == aurora::EngineStatus::Ok);

    // The child's world transform composes its parent's translation.
    aurora::Transform world;
    CHECK(engine->node_world_transform(scene, child, world, error) == aurora::EngineStatus::Ok);
    CHECK_STR_EQ(error, "");
    CHECK_NEAR(world.translation.x, 1.0, 1e-6);
    CHECK_NEAR(world.translation.y, 2.0, 1e-6);
    CHECK_NEAR(world.translation.z, 0.0, 1e-6);

    // Writing a world transform stores the matching local transform, so the
    // parent chain still applies afterwards.
    const aurora::Quat quarter_turn =
        aurora::Quat::from_axis_angle({0.0F, 1.0F, 0.0F}, 1.57079632679F);
    const aurora::Transform desired{.translation = {3.0F, 4.0F, 0.0F}, .rotation = quarter_turn};
    CHECK(engine->set_node_world_transform(scene, child, desired, error) ==
          aurora::EngineStatus::Ok);
    CHECK_STR_EQ(error, "");
    CHECK(engine->node_world_transform(scene, child, world, error) == aurora::EngineStatus::Ok);
    CHECK_NEAR(world.translation.x, 3.0, 1e-5);
    CHECK_NEAR(world.translation.y, 4.0, 1e-5);
    CHECK_NEAR(world.translation.z, 0.0, 1e-5);
    const aurora::Vec3 rotated_x = world.rotation.rotate({1.0F, 0.0F, 0.0F});
    CHECK_NEAR(rotated_x.x, 0.0, 1e-5);
    CHECK_NEAR(rotated_x.z, -1.0, 1e-5);

    // Moving the parent afterwards moves the child in world space.
    CHECK(engine->set_node_transform(scene, root,
                                     aurora::Transform{.translation = {2.0F, 0.0F, 0.0F}},
                                     error) == aurora::EngineStatus::Ok);
    CHECK(engine->node_world_transform(scene, child, world, error) == aurora::EngineStatus::Ok);
    CHECK_NEAR(world.translation.x, 4.0, 1e-5);
    CHECK_NEAR(world.translation.y, 4.0, 1e-5);

    // Invalid, stale, and foreign handles are rejected.
    CHECK(engine->node_world_transform(scene, {}, world, error) ==
          aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());
    CHECK(engine->set_node_world_transform(scene, {}, desired, error) ==
          aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());

    const auto other_engine = aurora::Engine::create(error);
    CHECK(other_engine != nullptr);
    if (other_engine != nullptr) {
        aurora::SceneHandle foreign_scene;
        CHECK(other_engine->create_scene(foreign_scene, error) == aurora::EngineStatus::Ok);
        aurora::NodeHandle foreign_node;
        CHECK(other_engine->create_node(foreign_scene, {}, foreign_node, error) ==
              aurora::EngineStatus::Ok);
        CHECK(engine->node_world_transform(foreign_scene, foreign_node, world, error) ==
              aurora::EngineStatus::InvalidArgument);
        CHECK(!error.empty());
    }

    CHECK(engine->destroy_scene(scene, error) == aurora::EngineStatus::Ok);
    CHECK(engine->node_world_transform(scene, child, world, error) ==
          aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());

    engine->shutdown();
    if (other_engine != nullptr) {
        other_engine->shutdown();
    }
}

AURORA_TEST(bloom_intensity_is_validated_and_set_before_initialize) {
    std::string error;
    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        return;
    }

    aurora::SceneHandle scene;
    CHECK(engine->create_scene(scene, error) == aurora::EngineStatus::Ok);
    CHECK(scene);

    // Bloom is Scene state, so it is legal before initialize. Zero is the
    // default and leaves the tone-mapped image unchanged.
    error = "stale";
    CHECK(engine->set_scene_bloom_intensity(scene, 0.0F, error) == aurora::EngineStatus::Ok);
    CHECK_STR_EQ(error, "");
    CHECK(engine->set_scene_bloom_intensity(scene, 1.5F, error) == aurora::EngineStatus::Ok);
    CHECK_STR_EQ(error, "");

    const float invalid_values[] = {-1.0F, std::numeric_limits<float>::infinity(),
                                    -std::numeric_limits<float>::infinity(),
                                    std::numeric_limits<float>::quiet_NaN()};
    for (const float invalid : invalid_values) {
        error = "stale";
        CHECK(engine->set_scene_bloom_intensity(scene, invalid, error) ==
              aurora::EngineStatus::InvalidArgument);
        CHECK(!error.empty());
    }

    // Invalid, stale, and foreign scene handles are rejected.
    error.clear();
    CHECK(engine->set_scene_bloom_intensity(aurora::SceneHandle{}, 1.0F, error) ==
          aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());

    const auto other_engine = aurora::Engine::create(error);
    CHECK(other_engine != nullptr);
    if (other_engine != nullptr) {
        aurora::SceneHandle foreign;
        CHECK(other_engine->create_scene(foreign, error) == aurora::EngineStatus::Ok);
        error.clear();
        CHECK(engine->set_scene_bloom_intensity(foreign, 1.0F, error) ==
              aurora::EngineStatus::InvalidArgument);
        CHECK(!error.empty());
    }

    CHECK(engine->destroy_scene(scene, error) == aurora::EngineStatus::Ok);
    error.clear();
    CHECK(engine->set_scene_bloom_intensity(scene, 1.0F, error) ==
          aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());

    engine->shutdown();
    if (other_engine != nullptr) {
        other_engine->shutdown();
    }
}

AURORA_TEST(engine_shutdown_is_idempotent) {
    std::string error;
    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        return;
    }

    engine->shutdown();
    engine->shutdown();

    CHECK(engine->render_frame(error) == aurora::EngineStatus::NotInitialized);
    CHECK(engine->device().name.empty());
}

AURORA_TEST(engine_names_are_descriptive) {
    CHECK_STR_EQ(aurora::to_string(aurora::EngineStatus::Ok), "ok");
    CHECK_STR_EQ(aurora::to_string(aurora::EngineStatus::VulkanError), "Vulkan error");
    CHECK_STR_EQ(aurora::to_string(aurora::DeviceType::DiscreteGpu), "discrete GPU");
    CHECK_STR_EQ(aurora::to_string(aurora::DeviceType::Cpu), "CPU device");
}

AURORA_TEST(environment_settings_are_cpu_side_and_legal_before_initialize) {
    std::string error;
    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    CHECK_STR_EQ(error, "");
    if (engine == nullptr) {
        return;
    }

    aurora::SceneHandle scene;
    CHECK(engine->create_scene(scene, error) == aurora::EngineStatus::Ok);
    CHECK(scene);

    // A Scene starts without an Environment, and its settings still apply.
    CHECK(!engine->environment(scene));
    error.clear();
    CHECK(engine->set_scene_environment_intensity(scene, 1.5F, error) == aurora::EngineStatus::Ok);
    CHECK_STR_EQ(error, "");
    CHECK(engine->set_scene_environment_rotation(scene, -0.75F, error) == aurora::EngineStatus::Ok);
    CHECK_STR_EQ(error, "");

    // Clearing a Scene that has no Environment is a no-op.
    CHECK(engine->clear_scene_environment(scene, error) == aurora::EngineStatus::Ok);
    CHECK_STR_EQ(error, "");
    CHECK(!engine->environment(scene));

    // Loading prepares GPU maps, so it needs an initialized engine.
    aurora::EnvironmentHandle environment;
    error.clear();
    CHECK(engine->load_environment(scene, "fixtures/ibl-sky.hdr", environment, error) ==
          aurora::EngineStatus::NotInitialized);
    CHECK(!error.empty());
    CHECK(!environment);

    // An empty path is invalid before the lifecycle check.
    error.clear();
    CHECK(engine->load_environment(scene, "", environment, error) ==
          aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());
    CHECK(!environment);

    engine->shutdown();
}

AURORA_TEST(environment_api_rejects_invalid_stale_and_foreign_scenes) {
    std::string error;
    const auto engine = aurora::Engine::create(error);
    const auto other_engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    CHECK(other_engine != nullptr);
    if (engine == nullptr || other_engine == nullptr) {
        return;
    }

    aurora::SceneHandle scene;
    aurora::SceneHandle foreign_scene;
    CHECK(engine->create_scene(scene, error) == aurora::EngineStatus::Ok);
    CHECK(other_engine->create_scene(foreign_scene, error) == aurora::EngineStatus::Ok);
    CHECK(scene);
    CHECK(foreign_scene);

    const auto invalid = [&](aurora::SceneHandle handle) {
        error = "stale";
        CHECK(engine->set_scene_environment_intensity(handle, 1.0F, error) ==
              aurora::EngineStatus::InvalidArgument);
        CHECK(!error.empty());
        error = "stale";
        CHECK(engine->set_scene_environment_rotation(handle, 0.0F, error) ==
              aurora::EngineStatus::InvalidArgument);
        CHECK(!error.empty());
        error = "stale";
        CHECK(engine->clear_scene_environment(handle, error) ==
              aurora::EngineStatus::InvalidArgument);
        CHECK(!error.empty());
        CHECK(!engine->environment(handle));

        aurora::EnvironmentHandle environment;
        error = "stale";
        CHECK(engine->load_environment(handle, "fixtures/ibl-sky.hdr", environment, error) ==
              aurora::EngineStatus::InvalidArgument);
        CHECK(!error.empty());
        CHECK(!environment);
    };
    invalid(aurora::SceneHandle{});
    invalid(foreign_scene);

    // Values are validated for a valid Scene independent of the lifecycle.
    for (const float intensity :
         {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -0.5F}) {
        error = "stale";
        CHECK(engine->set_scene_environment_intensity(scene, intensity, error) ==
              aurora::EngineStatus::InvalidArgument);
        CHECK(!error.empty());
    }
    for (const float rotation :
         {std::numeric_limits<float>::quiet_NaN(), -std::numeric_limits<float>::infinity()}) {
        error = "stale";
        CHECK(engine->set_scene_environment_rotation(scene, rotation, error) ==
              aurora::EngineStatus::InvalidArgument);
        CHECK(!error.empty());
    }

    CHECK(engine->destroy_scene(scene, error) == aurora::EngineStatus::Ok);
    invalid(scene);
    CHECK(engine->destroy_scene(foreign_scene, error) == aurora::EngineStatus::InvalidArgument);

    // Shutdown makes the surviving Scene's handles invalid too.
    engine->shutdown();
    invalid(foreign_scene);
    other_engine->shutdown();
}
