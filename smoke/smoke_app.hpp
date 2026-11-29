#pragma once

#include <aurora/engine.hpp>
#include <aurora/log.hpp>
#include <aurora/window.hpp>

#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace aurora::smoke {

// Produces the window the smoke run drives. Returns nullptr and fills `error`
// when the window cannot be created.
using WindowFactory = std::function<std::unique_ptr<Window>(std::string& error)>;

// Produces the engine the smoke run drives. Returns nullptr and fills `error`
// when no engine backend can be created.
using EngineFactory = std::function<std::unique_ptr<Engine>(std::string& error)>;

// Runs the non-interactive acceptance sequence: creates a window and engine,
// initializes, loads `scene_path`, renders a fixed number of frames, drives a
// resize burst of several alternating client sizes and renders after each,
// reports the zero size a minimized window has and renders (which must pause
// and return Ok), restores the size and renders again, shuts down, then
// initializes, loads the scene again, renders one frame, and shuts down a
// second time. Returns 0 when every step succeeds and 1 when any step fails,
// logging the failure to `logger`.
int run(const WindowFactory& window_factory, const EngineFactory& engine_factory,
        std::string_view scene_path, Logger& logger);

}  // namespace aurora::smoke
