#include "app.hpp"

#include <aurora/log.hpp>
#include <aurora/version.hpp>
#include <aurora/window.hpp>

#include <iostream>
#include <string>
#include <string_view>

namespace {

constexpr int kDefaultWindowWidth = 1280;
constexpr int kDefaultWindowHeight = 720;

bool has_version_flag(int argc, char** argv) {
    for (int index = 1; index < argc; ++index) {
        if (std::string_view(argv[index]) == "--version") {
            return true;
        }
    }
    return false;
}

std::string window_title() {
    return "Aurora " + std::string(aurora::version_string());
}

}  // namespace

int main(int argc, char** argv) {
    const std::string title = window_title();

    if (has_version_flag(argc, argv)) {
        std::cout << title << '\n';
        return 0;
    }

    aurora::Logger logger;
    logger.info(title);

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

    return aurora::viewer::run(window_factory, engine_factory, title, logger);
}
