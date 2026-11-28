#pragma once

#include <aurora/log.hpp>
#include <aurora/window.hpp>

#include <functional>
#include <memory>
#include <string>

namespace aurora::viewer {

// Produces the window the Viewer drives. Returns nullptr and fills `error`
// when the window cannot be created.
using WindowFactory = std::function<std::unique_ptr<Window>(std::string& error)>;

// Creates the window through `window_factory`, pumps its events until the user
// asks to close it, then destroys it. Returns 0 on a normal close and non-zero
// when window creation fails.
int run(const WindowFactory& window_factory, Logger& logger);

}  // namespace aurora::viewer
