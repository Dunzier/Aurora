#include "options.hpp"

#include <string_view>

namespace aurora::viewer {

Options parse_options(int argc, const char* const* argv) {
    Options options;
    bool have_scene_path = false;
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument(argv[index] == nullptr ? "" : argv[index]);
        if (argument == "--version") {
            options.show_version = true;
            continue;
        }
        if (!argument.empty() && argument.front() == '-') {
            options.error = "unknown option: " + std::string(argument);
            return options;
        }
        if (have_scene_path) {
            options.error = "only one scene path may be given";
            return options;
        }
        options.scene_path = argument;
        have_scene_path = true;
    }
    return options;
}

}  // namespace aurora::viewer
