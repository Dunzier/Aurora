#pragma once

#include <aurora/engine.hpp>
#include <aurora/log.hpp>
#include <aurora/window.hpp>

#include <functional>
#include <memory>
#include <string>

namespace aurora::smoke {

// Produces the window the smoke run drives. Returns nullptr and fills `error`
// when the window cannot be created.
using WindowFactory = std::function<std::unique_ptr<Window>(std::string& error)>;

// Produces the engine the smoke run drives. Returns nullptr and fills `error`
// when no engine backend can be created.
using EngineFactory = std::function<std::unique_ptr<Engine>(std::string& error)>;

// Runs the non-interactive acceptance sequence: creates a window and engine,
// initializes, renders a fixed number of frames, resizes the window once,
// renders again, shuts down, then initializes and shuts down a second time.
// Returns 0 when every step succeeds and 1 when any step fails, logging the
// failure to `logger`.
int run(const WindowFactory& window_factory, const EngineFactory& engine_factory, Logger& logger);

}  // namespace aurora::smoke
