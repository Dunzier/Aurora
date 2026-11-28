#include "smoke_app.hpp"

#include <aurora/log.hpp>
#include <aurora/version.hpp>
#include <aurora/window.hpp>

#include <string>
#include <string_view>

namespace {

constexpr int kSmokeWindowWidth = 640;
constexpr int kSmokeWindowHeight = 480;
constexpr std::string_view kDefaultScene = "assets/fixtures/solid.glb";

std::string window_title() {
    return "Aurora " + std::string(aurora::version_string()) + " smoke";
}

}  // namespace

int main() {
    aurora::Logger logger;
    const std::string title = window_title();
    logger.info(title);

    const std::string scene_path(kDefaultScene);

    const aurora::smoke::WindowFactory window_factory = [&title](std::string& error) {
        return aurora::Window::create(
            {.title = title, .size = {kSmokeWindowWidth, kSmokeWindowHeight}}, error);
    };
    const aurora::smoke::EngineFactory engine_factory = [](std::string& error) {
        return aurora::Engine::create(error);
    };

    return aurora::smoke::run(window_factory, engine_factory, scene_path, logger);
}
