#include "app.hpp"
#include "options.hpp"

#include <aurora/log.hpp>
#include <aurora/version.hpp>
#include <aurora/window.hpp>

#include <iostream>
#include <string>

namespace {

constexpr int kDefaultWindowWidth = 1280;
constexpr int kDefaultWindowHeight = 720;

std::string window_title() {
    return "Aurora " + std::string(aurora::version_string());
}

}  // namespace

int main(int argc, char** argv) {
    const std::string title = window_title();
    const aurora::viewer::Options options = aurora::viewer::parse_options(argc, argv);

    if (options.show_version) {
        std::cout << title << '\n';
        return 0;
    }

    aurora::Logger logger;
    logger.info(title);
    if (!options.error.empty()) {
        logger.error(options.error);
        return 1;
    }

    const aurora::viewer::WindowFactory window_factory = [&title](std::string& error) {
        const aurora::WindowDesc desc{
            .title = title,
            .size = {kDefaultWindowWidth, kDefaultWindowHeight},
        };
        return aurora::Window::create(desc, error);
    };

    const aurora::viewer::EngineFactory engine_factory = [](std::string& error) {
        return aurora::Engine::create(error);
    };

    return aurora::viewer::run(window_factory, engine_factory, options.scene_path,
                               options.environment_path, aurora::viewer::scene_settings(options),
                               options.msaa_samples, aurora::viewer::should_orbit(options), title,
                               logger);
}
