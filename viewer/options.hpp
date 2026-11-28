#pragma once

#include <string>

namespace aurora::viewer {

// The command line Aurora's reference Viewer accepts: an optional scene path
// and the --version flag. With no path the bundled BoxTextured sample loads
// from the top-level assets directory relative to the working directory.
struct Options {
    bool show_version = false;
    std::string scene_path = "assets/BoxTextured/glTF-Binary/BoxTextured.glb";
    std::string error;
};

[[nodiscard]] Options parse_options(int argc, const char* const* argv);

}  // namespace aurora::viewer
