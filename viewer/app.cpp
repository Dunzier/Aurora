#include "app.hpp"

#include <chrono>
#include <string>
#include <thread>

namespace aurora::viewer {
namespace {

using namespace std::chrono_literals;

// Until the renderer exists there is no present to pace the loop, so tick at
// roughly 60 Hz instead of spinning a core on an empty event pump.
constexpr auto kIdleFrameInterval = 16ms;

}  // namespace

int run(const WindowFactory& window_factory, Logger& logger) {
    std::string error;
    std::unique_ptr<Window> window = window_factory(error);
    if (!window) {
        logger.error(error.empty() ? "failed to create the window"
                                   : "failed to create the window: " + error);
        return 1;
    }

    window->set_resize_callback([&logger](WindowSize size) {
        logger.info("window resized to " + std::to_string(size.width) + 'x' +
                    std::to_string(size.height));
    });

    while (window->pump_events()) {
        std::this_thread::sleep_for(kIdleFrameInterval);
    }

    window->close();
    return 0;
}

}  // namespace aurora::viewer
