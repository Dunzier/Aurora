#include "options.hpp"

#include <string_view>

namespace aurora::viewer {

Options parse_options(int argc, const char* const* argv) {
    Options options;
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument(argv[index] == nullptr ? "" : argv[index]);
        if (argument == "--version") {
            options.show_version = true;
            continue;
        }
        if (argument == "--environment") {
            if (options.environment_supplied) {
                options.error = "only one environment may be given";
                return options;
            }
            if (index + 1 >= argc) {
                options.error = "--environment requires a path or 'none'";
                return options;
            }
            const std::string_view value(argv[++index] == nullptr ? "" : argv[index]);
            if (value.empty()) {
                options.error = "--environment requires a path or 'none'";
                return options;
            }
            options.environment_path = value == "none" ? std::string() : std::string(value);
            options.environment_supplied = true;
            continue;
        }
        if (!argument.empty() && argument.front() == '-') {
            options.error = "unknown option: " + std::string(argument);
            return options;
        }
        if (options.scene_supplied) {
            options.error = "only one scene path may be given";
            return options;
        }
        options.scene_path = argument;
        options.scene_supplied = true;
    }
    return options;
}

SceneSettings scene_settings(const Options& options) noexcept {
    if (options.scene_supplied || options.environment_supplied) {
        return SceneSettings{};
    }
    return kShowcaseSettings;
}

}  // namespace aurora::viewer
