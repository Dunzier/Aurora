#pragma once

#include "showcase.hpp"

#include <cstdint>
#include <string>

namespace aurora::viewer {

// The command line Aurora's reference Viewer accepts: an optional scene path,
// `--environment <path>` or `--environment none`, `--msaa <1|2|4|8>`,
// `--orbit` or `--no-orbit`, and the --version flag. An empty
// `environment_path` means no Environment: no image-based lighting and no
// Skybox.
struct Options {
    bool show_version = false;
    std::string scene_path = kShowcaseScenePath;
    std::string environment_path = kShowcaseEnvironmentPath;
    std::uint32_t msaa_samples = 4;
    bool orbit = false;
    bool scene_supplied = false;
    bool environment_supplied = false;
    bool msaa_supplied = false;
    bool orbit_supplied = false;
    std::string error;
};

[[nodiscard]] Options parse_options(int argc, const char* const* argv);

// The bundled Showcase (no scene path supplied) orbits by default; a supplied
// scene stays static unless --orbit is given. --no-orbit always disables it.
[[nodiscard]] bool should_orbit(const Options& options) noexcept;

// The tuned settings for the bundled Showcase and Environment, and neutral
// settings (exposure 1, Environment intensity 1, rotation 0) whenever the user
// supplied a Scene or an Environment.
[[nodiscard]] SceneSettings scene_settings(const Options& options) noexcept;

}  // namespace aurora::viewer
