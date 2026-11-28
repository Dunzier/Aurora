#include "app.hpp"

#include <chrono>
#include <string>
#include <thread>

namespace aurora::viewer {
namespace {

using namespace std::chrono_literals;

// Until present pacing exists the loop has nothing to wait on, so tick at
// roughly 60 Hz instead of spinning a core on an empty event pump.
constexpr auto kIdleFrameInterval = 16ms;

std::string window_resize_message(WindowSize size) {
    return "window resized to " + std::to_string(size.width) + 'x' + std::to_string(size.height);
}

}  // namespace

int run(const WindowFactory& window_factory, const EngineFactory& engine_factory, Logger& logger) {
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

    const DeviceInfo& device = engine->device();
    logger.info("Vulkan device: " + device.name + " (" + std::string(to_string(device.type)) + ')');

    window->set_resize_callback([&logger, &engine](WindowSize size) {
        logger.info(window_resize_message(size));
        std::string resize_error;
        if (engine->resize(size, resize_error) != EngineStatus::Ok) {
            logger.error("failed to resize the engine: " + resize_error);
        }
    });

    while (window->pump_events()) {
        std::string frame_error;
        if (engine->render_frame(frame_error) != EngineStatus::Ok) {
            logger.error("failed to render a frame: " + frame_error);
            engine->shutdown();
            window->close();
            return 1;
        }
        std::this_thread::sleep_for(kIdleFrameInterval);
    }

    engine->shutdown();
    window->close();
    return 0;
}

}  // namespace aurora::viewer
