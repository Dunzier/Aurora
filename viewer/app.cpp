#include "app.hpp"

#include <chrono>
#include <string>
#include <string_view>
#include <thread>

namespace aurora::viewer {
namespace {

using namespace std::chrono_literals;

// A minimized window has no image to present, so FIFO no longer paces the
// loop; sleep instead of spinning until the window is restored.
constexpr auto kMinimizedFrameInterval = 16ms;

std::string window_resize_message(WindowSize size) {
    return "window resized to " + std::to_string(size.width) + 'x' + std::to_string(size.height);
}

}  // namespace

int run(const WindowFactory& window_factory, const EngineFactory& engine_factory,
        std::string_view scene_path, std::string_view window_title, Logger& logger) {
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

    const EngineDesc desc{.window = window->native_handle(), .size = window->size()};
    if (engine->initialize(desc, error) != EngineStatus::Ok) {
        logger.error("failed to initialize the engine: " + error);
        engine->shutdown();
        window->close();
        return 1;
    }

    error.clear();
    SceneHandle scene;
    if (engine->load_scene(scene_path, scene, error) != EngineStatus::Ok) {
        logger.error("failed to load scene '" + std::string(scene_path) + "': " + error);
        engine->shutdown();
        window->close();
        return 1;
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

    while (window->pump_events()) {
        if (minimized) {
            std::this_thread::sleep_for(kMinimizedFrameInterval);
            continue;
        }

        std::string frame_error;
        if (engine->render_scene(scene, frame_error) != EngineStatus::Ok) {
            logger.error("failed to render the scene: " + frame_error);
            engine->shutdown();
            window->close();
            return 1;
        }
    }

    engine->shutdown();
    window->close();
    return 0;
}

}  // namespace aurora::viewer
