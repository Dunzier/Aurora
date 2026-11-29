#include "smoke_app.hpp"

#include <chrono>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace aurora::smoke {
namespace {

using namespace std::chrono_literals;

constexpr int kFramesBeforeResizeBurst = 3;
constexpr int kFramesAfterResizeBurst = 2;
constexpr int kFramesAfterRestore = 2;
constexpr int kFramesAfterSecondLifecycle = 1;
// Alternating sizes, the first larger than the smoke window's initial client
// area, so recreation grows and shrinks the swapchain in quick succession.
constexpr WindowSize kResizeBurst[] = {
    {960, 720},
    {480, 360},
    {800, 600},
};
constexpr WindowSize kMinimizedSize{0, 0};
constexpr auto kResizeTimeout = 5s;
constexpr auto kResizePollInterval = 10ms;

std::string size_text(WindowSize size) {
    return std::to_string(size.width) + 'x' + std::to_string(size.height);
}

std::string device_text(const DeviceInfo& device) {
    return "Vulkan device: " + device.name + " (" + std::string(to_string(device.type)) + ')';
}

bool render_scene(Window& window, Engine& engine, SceneHandle scene, std::string& error) {
    if (!window.pump_events()) {
        error = "the window closed during the smoke run";
        return false;
    }
    return engine.render_scene(scene, error) == EngineStatus::Ok;
}

bool render_frames(Window& window, Engine& engine, SceneHandle scene, int count,
                   std::string& error) {
    for (int frame = 0; frame < count; ++frame) {
        if (!render_scene(window, engine, scene, error)) {
            return false;
        }
    }
    return true;
}

// Waits for the platform to apply the requested resize. A window manager may
// adjust the geometry, so the observed size is what the engine must be told;
// the request only has to produce a new drawable client area.
bool wait_for_resize(Window& window, WindowSize previous, WindowSize& observed,
                     std::string& error) {
    const auto deadline = std::chrono::steady_clock::now() + kResizeTimeout;
    while (true) {
        const WindowSize current = window.size();
        if (!is_minimized(current) && current != previous) {
            observed = current;
            return true;
        }
        if (!window.pump_events()) {
            error = "the window closed while waiting for the resize";
            return false;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            error = "the window did not report a new client size";
            return false;
        }
        std::this_thread::sleep_for(kResizePollInterval);
    }
}

}  // namespace

int run(const WindowFactory& window_factory, const EngineFactory& engine_factory,
        std::string_view scene_path, Logger& logger) {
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

    auto fail = [&](std::string_view message) {
        logger.error(std::string(message));
        engine->shutdown();
        window->close();
        return 1;
    };

    const WindowSize initial_size = window->size();
    EngineDesc desc{.window = window->native_handle(), .size = initial_size};
    if (engine->initialize(desc, error) != EngineStatus::Ok) {
        return fail("failed to initialize the engine: " + error);
    }
    logger.info(device_text(engine->device()));

    SceneHandle scene;
    if (engine->load_scene(scene_path, scene, error) != EngineStatus::Ok) {
        return fail("failed to load the scene: " + error);
    }
    logger.info("scene: " + std::string(scene_path));

    if (!render_frames(*window, *engine, scene, kFramesBeforeResizeBurst, error)) {
        return fail("failed to render a frame: " + error);
    }

    // A rapid burst of alternating sizes: each one is observed, forwarded to
    // the engine, and followed by a frame that proves the recreated swapchain
    // presents. The one-off frame keeps the run short while still exercising
    // consecutive recreations.
    WindowSize current_size = initial_size;
    for (const WindowSize requested : kResizeBurst) {
        logger.info("resizing the window to " + size_text(requested));
        if (!window->set_size(requested, error)) {
            return fail("failed to resize the window: " + error);
        }
        WindowSize observed{};
        if (!wait_for_resize(*window, current_size, observed, error)) {
            return fail("failed to observe the window resize: " + error);
        }
        current_size = observed;
        logger.info("window resized to " + size_text(observed));
        if (engine->resize(observed, error) != EngineStatus::Ok) {
            return fail("failed to resize the engine: " + error);
        }
        if (!render_frames(*window, *engine, scene, 1, error)) {
            return fail("failed to render a frame: " + error);
        }
    }
    if (!render_frames(*window, *engine, scene, kFramesAfterResizeBurst, error)) {
        return fail("failed to render a frame after the resize burst: " + error);
    }

    // A minimized window reports zero client area. Drive that documented
    // contract directly: the engine must pause and return Ok, then resume once
    // the restored size arrives.
    logger.info("window minimized: reporting a zero client size");
    if (engine->resize(kMinimizedSize, error) != EngineStatus::Ok) {
        return fail("failed to report the minimized window: " + error);
    }
    if (!render_scene(*window, *engine, scene, error)) {
        return fail("failed to render a frame while minimized: " + error);
    }
    logger.info("window restored to " + size_text(current_size));
    if (engine->resize(current_size, error) != EngineStatus::Ok) {
        return fail("failed to report the restored window: " + error);
    }
    if (!render_frames(*window, *engine, scene, kFramesAfterRestore, error)) {
        return fail("failed to render a frame after the window was restored: " + error);
    }

    engine->shutdown();

    // A second initialize/load/render/shutdown cycle proves shutdown leaves no
    // Vulkan objects or scenes behind for the next run.
    desc.size = window->size();
    if (engine->initialize(desc, error) != EngineStatus::Ok) {
        return fail("failed to initialize the engine again: " + error);
    }
    logger.info(device_text(engine->device()));
    scene = SceneHandle{};
    if (engine->load_scene(scene_path, scene, error) != EngineStatus::Ok) {
        return fail("failed to load the scene again: " + error);
    }
    if (!render_frames(*window, *engine, scene, kFramesAfterSecondLifecycle, error)) {
        return fail("failed to render a frame after reinitializing: " + error);
    }
    engine->shutdown();

    window->close();
    logger.info("smoke run passed");
    return 0;
}

}  // namespace aurora::smoke
