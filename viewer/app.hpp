#pragma once

#include <aurora/engine.hpp>
#include <aurora/log.hpp>
#include <aurora/window.hpp>

#include "showcase.hpp"

#include <chrono>
#include <cstdint>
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

// Supplies the time that paces the Viewer's periodic GPU timing log. Tests
// replace it to drive the interval without waiting.
using Clock = std::function<std::chrono::steady_clock::time_point()>;

// Creates the window and engine through their factories, applies
// `msaa_samples` before initializing the engine against the window's native
// handle, loads `scene_path`, applies `settings`, and loads `environment_path`
// when it is non-empty. It logs the selected device, the scene, and the
// Environment (or that there is none), and titles the window with
// `window_title` and the device name. Then pumps events and renders the scene
// until the user asks to close the window, logging the engine's GPU timing
// snapshot every five seconds. Shuts the engine down before destroying the
// window. Returns 0 on a normal close and non-zero when any lifecycle call
// fails.
//
// When `orbit` is set, the active camera turns one revolution per minute about
// +Y through a point kOrbitFocusDistance ahead of its authored pose,
// starting at that pose; elapsed time is measured from the first frame. A
// scene without an active camera renders static.
int run(
    const WindowFactory& window_factory, const EngineFactory& engine_factory,
    std::string_view scene_path, std::string_view environment_path, const SceneSettings& settings,
    std::uint32_t msaa_samples, bool orbit, std::string_view window_title, Logger& logger,
    Clock clock = [] { return std::chrono::steady_clock::now(); });

}  // namespace aurora::viewer
