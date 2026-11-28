#pragma once

#include <aurora/engine.hpp>
#include <aurora/log.hpp>
#include <aurora/window.hpp>

#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace aurora::viewer {

// Produces the window the Viewer drives. Returns nullptr and fills `error`
// when the window cannot be created.
using WindowFactory = std::function<std::unique_ptr<Window>(std::string& error)>;

// Produces the engine the Viewer drives. Returns nullptr and fills `error`
// when no engine backend can be created.
using EngineFactory = std::function<std::unique_ptr<Engine>(std::string& error)>;

// Creates the window and engine through their factories, initializes the
// engine against the window's native handle, loads `scene_path`, logs the
// selected device, and titles the window with `window_title` and the device
// name. Then pumps events and renders the scene until the user asks to close
// the window. Shuts the engine down before destroying the window. Returns 0 on
// a normal close and non-zero when any lifecycle call fails.
int run(const WindowFactory& window_factory, const EngineFactory& engine_factory,
        std::string_view scene_path, std::string_view window_title, Logger& logger);

}  // namespace aurora::viewer
