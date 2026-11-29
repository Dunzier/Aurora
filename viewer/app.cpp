#include "app.hpp"

#include <chrono>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>

namespace aurora::viewer {
namespace {

using namespace std::chrono_literals;

// A minimized window has no image to present, so FIFO no longer paces the
// loop; sleep instead of spinning until the window is restored.
constexpr auto kMinimizedFrameInterval = 16ms;
constexpr auto kGpuTimingLogInterval = 5s;

std::string window_resize_message(WindowSize size) {
    return "window resized to " + std::to_string(size.width) + 'x' + std::to_string(size.height);
}

std::string milliseconds_text(double milliseconds) {
    std::ostringstream stream;
    stream << std::fixed << std::setprecision(3) << milliseconds;
    return stream.str();
}

std::string gpu_timing_message(const GpuTiming& timing) {
    if (!timing.available) {
        return "GPU timing: unavailable";
    }
    std::string message =
        "GPU timing: " + milliseconds_text(timing.total_milliseconds) + " ms total";
    for (const GpuPassTiming& pass : timing.passes) {
        message += ", " + pass.name + ' ' + milliseconds_text(pass.milliseconds) + " ms";
    }
    return message;
}

// Applies the Scene settings the Viewer was asked for. On failure `error`
// names the setting; the caller shuts the engine down.
bool apply_scene_settings(Engine& engine, SceneHandle scene, const SceneSettings& settings,
                          std::string& error) {
    if (engine.set_scene_exposure(scene, settings.exposure, error) != EngineStatus::Ok) {
        error = "failed to set the scene exposure: " + error;
        return false;
    }
    if (engine.set_scene_environment_intensity(scene, settings.environment_intensity, error) !=
        EngineStatus::Ok) {
        error = "failed to set the environment intensity: " + error;
        return false;
    }
    if (engine.set_scene_environment_rotation(scene, settings.environment_rotation, error) !=
        EngineStatus::Ok) {
        error = "failed to set the environment rotation: " + error;
        return false;
    }
    if (engine.set_scene_bloom_intensity(scene, settings.bloom_intensity, error) !=
        EngineStatus::Ok) {
        error = "failed to set the bloom intensity: " + error;
        return false;
    }
    return true;
}

// One revolution per minute about +Y.
constexpr float kOrbitRadiansPerSecond = 6.28318530717958647692F / 60.0F;

struct OrbitCamera {
    NodeHandle node;
    Transform initial;
    Vec3 focus;
};

// Turns the camera about +Y through its focus point, preserving the authored
// elevation and radius and keeping its orientation relative to the focus.
bool apply_orbit(Engine& engine, SceneHandle scene, const OrbitCamera& orbit, float seconds,
                 std::string& error) {
    const Quat delta = Quat::from_axis_angle({0.0F, 1.0F, 0.0F}, kOrbitRadiansPerSecond * seconds);
    Transform world = orbit.initial;
    world.translation = orbit.focus + delta.rotate(orbit.initial.translation - orbit.focus);
    world.rotation = (delta * orbit.initial.rotation).normalized();
    if (engine.set_node_world_transform(scene, orbit.node, world, error) != EngineStatus::Ok) {
        error = "failed to orbit the camera: " + error;
        return false;
    }
    return true;
}

}  // namespace

int run(const WindowFactory& window_factory, const EngineFactory& engine_factory,
        std::string_view scene_path, std::string_view environment_path,
        const SceneSettings& settings, std::uint32_t msaa_samples, bool orbit,
        std::string_view window_title, Logger& logger, Clock clock) {
    std::string error;
    std::unique_ptr<Window> window = window_factory(error);
    if (!window) {
        logger.error(error.empty() ? "failed to create the window"
                                   : "failed to create the window: " + error);
        return 1;
    }

    error.clear();
    std::unique_ptr<Engine> engine = engine_factory(error);
    if (!engine) {
        logger.error(error.empty() ? "failed to create the engine"
                                   : "failed to create the engine: " + error);
        window->close();
        return 1;
    }

    const auto fail = [&](const std::string& message) {
        logger.error(message);
        engine->shutdown();
        window->close();
        return 1;
    };

    // The sample count is engine state, so it is applied before the engine
    // creates its targets and pipelines.
    if (engine->set_msaa_samples(msaa_samples, error) != EngineStatus::Ok) {
        return fail("failed to set the MSAA sample count: " + error);
    }

    const EngineDesc desc{.window = window->native_handle(), .size = window->size()};
    if (engine->initialize(desc, error) != EngineStatus::Ok) {
        return fail("failed to initialize the engine: " + error);
    }

    error.clear();
    SceneHandle scene;
    if (engine->load_scene(scene_path, scene, error) != EngineStatus::Ok) {
        return fail("failed to load scene '" + std::string(scene_path) + "': " + error);
    }

    if (!apply_scene_settings(*engine, scene, settings, error)) {
        return fail(error);
    }

    if (!environment_path.empty()) {
        EnvironmentHandle environment;
        if (engine->load_environment(scene, environment_path, environment, error) !=
            EngineStatus::Ok) {
            return fail("failed to load environment '" + std::string(environment_path) +
                        "': " + error);
        }
        logger.info("environment: " + std::string(environment_path));
    } else {
        logger.info("environment: none");
    }

    const DeviceInfo& device = engine->device();
    logger.info("Vulkan device: " + device.name + " (" + std::string(to_string(device.type)) + ')');
    logger.info("scene: " + std::string(scene_path));
    window->set_title(std::string(window_title) + " - " + device.name);

    bool minimized = false;
    window->set_resize_callback([&logger, &engine, &minimized](WindowSize size) {
        minimized = is_minimized(size);
        logger.info(window_resize_message(size));
        std::string resize_error;
        if (engine->resize(size, resize_error) != EngineStatus::Ok) {
            logger.error("failed to resize the engine: " + resize_error);
        }
    });

    // Auto-orbit turns the active camera about a point kOrbitFocusDistance
    // ahead of its authored pose, keeping the authored elevation and radius.
    std::optional<OrbitCamera> orbit_camera;
    if (orbit) {
        const NodeHandle camera = engine->active_camera(scene);
        if (camera) {
            Transform camera_world;
            if (engine->node_world_transform(scene, camera, camera_world, error) !=
                EngineStatus::Ok) {
                return fail("failed to read the camera transform: " + error);
            }
            const Vec3 forward = camera_world.rotation.rotate({0.0F, 0.0F, -1.0F}).normalized();
            orbit_camera =
                OrbitCamera{.node = camera,
                            .initial = camera_world,
                            .focus = camera_world.translation + forward * kOrbitFocusDistance};
        }
    }

    auto next_gpu_timing_log = clock() + kGpuTimingLogInterval;
    std::optional<std::chrono::steady_clock::time_point> orbit_start;
    while (window->pump_events()) {
        if (minimized) {
            std::this_thread::sleep_for(kMinimizedFrameInterval);
            continue;
        }

        const auto now = clock();
        if (orbit_camera.has_value()) {
            // Elapsed time is measured from the first frame; that frame writes
            // the authored pose back unchanged.
            if (!orbit_start.has_value()) {
                orbit_start = now;
            }
            const float seconds = std::chrono::duration<float>(now - *orbit_start).count();
            if (!apply_orbit(*engine, scene, *orbit_camera, seconds, error)) {
                return fail(error);
            }
        }

        std::string frame_error;
        if (engine->render_scene(scene, frame_error) != EngineStatus::Ok) {
            logger.error("failed to render the scene: " + frame_error);
            engine->shutdown();
            window->close();
            return 1;
        }

        if (now >= next_gpu_timing_log) {
            logger.info(gpu_timing_message(engine->gpu_timing()));
            next_gpu_timing_log = now + kGpuTimingLogInterval;
        }
    }

    engine->shutdown();
    window->close();
    return 0;
}

}  // namespace aurora::viewer
