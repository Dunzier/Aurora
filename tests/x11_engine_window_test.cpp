#include <aurora/engine.hpp>
#include <aurora/window.hpp>

#include <chrono>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include <X11/Xlib.h>

#include "harness.hpp"
#include "x11_test_utils.hpp"

namespace {

constexpr int kFramesPerSize = 3;

}  // namespace

AURORA_TEST(engine_initializes_and_renders_on_an_x11_window) {
    std::string error;
    const auto window =
        aurora::Window::create({.title = "Aurora X11 engine test", .size = {320, 240}}, error);
    CHECK(window != nullptr);
    if (window == nullptr) {
        return;
    }

    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        window->close();
        return;
    }

    const aurora::EngineDesc desc{.window = window->native_handle(), .size = window->size()};
    const aurora::EngineStatus status = engine->initialize(desc, error);
    CHECK(status == aurora::EngineStatus::Ok);
    CHECK_STR_EQ(error, "");
    if (status != aurora::EngineStatus::Ok) {
        engine->shutdown();
        window->close();
        return;
    }

    CHECK(!engine->device().name.empty());
    CHECK(!engine->gpu_timing().available);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
    }

    const aurora::GpuTiming& clear_timing = engine->gpu_timing();
    CHECK(clear_timing.available);
    CHECK(clear_timing.total_milliseconds >= 0.0);
    CHECK_EQ(clear_timing.passes.size(), std::size_t{1});
    if (clear_timing.passes.size() == 1) {
        CHECK_STR_EQ(clear_timing.passes[0].name, "clear");
    }

    engine->shutdown();
    window->close();
}

AURORA_TEST(engine_loads_and_renders_a_scene_on_an_x11_window) {
    std::string error;
    const auto window =
        aurora::Window::create({.title = "Aurora X11 scene test", .size = {320, 240}}, error);
    CHECK(window != nullptr);
    if (window == nullptr) {
        return;
    }

    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        window->close();
        return;
    }

    const aurora::EngineDesc desc{.window = window->native_handle(), .size = window->size()};
    CHECK(engine->initialize(desc, error) == aurora::EngineStatus::Ok);

    const std::filesystem::path asset =
        std::filesystem::path(AURORA_ASSETS_DIR) / "BoxTextured/glTF-Binary/BoxTextured.glb";
    aurora::SceneHandle scene;
    error.clear();
    CHECK(engine->load_scene(asset.string(), scene, error) == aurora::EngineStatus::Ok);
    CHECK(error.empty());
    CHECK(scene);
    CHECK(engine->active_camera(scene));
    CHECK_EQ(engine->meshes(scene).size(), std::size_t{1});

    CHECK(engine->set_scene_exposure(scene, 2.0f, error) == aurora::EngineStatus::Ok);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
    }

    const aurora::GpuTiming& scene_timing = engine->gpu_timing();
    CHECK(scene_timing.available);
    CHECK(scene_timing.total_milliseconds >= 0.0);
    CHECK_EQ(scene_timing.passes.size(), std::size_t{3});
    if (scene_timing.passes.size() == 3) {
        CHECK_STR_EQ(scene_timing.passes[0].name, "shadow");
        CHECK_STR_EQ(scene_timing.passes[1].name, "opaque");
        CHECK_STR_EQ(scene_timing.passes[2].name, "tonemap");
    }

    Display* display = XOpenDisplay(nullptr);
    CHECK(display != nullptr);
    if (display != nullptr) {
        const auto xwindow = static_cast<::Window>(window->native_handle().value);
        CHECK(resize_x11_window(display, xwindow, 500, 400));
        CHECK(engine->resize({500, 400}, error) == aurora::EngineStatus::Ok);
        CHECK(engine->set_scene_exposure(scene, 0.5f, error) == aurora::EngineStatus::Ok);
        for (int frame = 0; frame < kFramesPerSize; ++frame) {
            CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
        }
        XCloseDisplay(display);
    }

    error.clear();
    CHECK(engine->render_scene(aurora::SceneHandle{}, error) ==
          aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());

    engine->shutdown();
    CHECK(engine->meshes(scene).empty());
    window->close();
}

AURORA_TEST(engine_resizes_on_an_x11_window) {
    std::string error;
    const auto window =
        aurora::Window::create({.title = "Aurora X11 resize test", .size = {320, 240}}, error);
    CHECK(window != nullptr);
    if (window == nullptr) {
        return;
    }

    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        window->close();
        return;
    }

    const aurora::EngineDesc desc{.window = window->native_handle(), .size = window->size()};
    CHECK(engine->initialize(desc, error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    Display* display = XOpenDisplay(nullptr);
    CHECK(display != nullptr);
    if (display == nullptr) {
        engine->shutdown();
        window->close();
        return;
    }
    const auto xwindow = static_cast<::Window>(window->native_handle().value);

    CHECK(resize_x11_window(display, xwindow, 500, 400));
    const aurora::WindowSize resized{500, 400};
    CHECK(engine->resize(resized, error) == aurora::EngineStatus::Ok);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
    }

    // Resize without notifying the engine so the next acquire or present
    // reports the surface change and the explicit recovery path runs.
    CHECK(resize_x11_window(display, xwindow, 640, 480));
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    engine->shutdown();
    window->close();
    XCloseDisplay(display);
}

AURORA_TEST(engine_can_initialize_again_after_shutdown_on_an_x11_window) {
    std::string error;
    const auto window =
        aurora::Window::create({.title = "Aurora X11 restart test", .size = {320, 240}}, error);
    CHECK(window != nullptr);
    if (window == nullptr) {
        return;
    }

    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        window->close();
        return;
    }

    const aurora::EngineDesc desc{.window = window->native_handle(), .size = window->size()};
    for (int cycle = 0; cycle < 2; ++cycle) {
        const aurora::EngineStatus status = engine->initialize(desc, error);
        CHECK(status == aurora::EngineStatus::Ok);
        if (status != aurora::EngineStatus::Ok) {
            engine->shutdown();
            window->close();
            return;
        }
        CHECK(!engine->device().name.empty());
        CHECK(!engine->gpu_timing().available);
        CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
        engine->shutdown();
    }

    engine->shutdown();
    window->close();
}

AURORA_TEST(engine_pauses_while_an_x11_window_is_minimized) {
    std::string error;
    const auto window =
        aurora::Window::create({.title = "Aurora X11 minimize test", .size = {320, 240}}, error);
    CHECK(window != nullptr);
    if (window == nullptr) {
        return;
    }

    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        window->close();
        return;
    }

    const aurora::EngineDesc desc{.window = window->native_handle(), .size = window->size()};
    CHECK(engine->initialize(desc, error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    std::vector<aurora::WindowSize> forwarded;
    window->set_resize_callback([&engine, &forwarded](aurora::WindowSize size) {
        forwarded.push_back(size);
        std::string resize_error;
        engine->resize(size, resize_error);
    });

    Display* display = XOpenDisplay(nullptr);
    CHECK(display != nullptr);
    if (display == nullptr) {
        engine->shutdown();
        window->close();
        return;
    }
    const auto xwindow = static_cast<::Window>(window->native_handle().value);
    CHECK(wait_viewable(display, xwindow));
    CHECK(window->pump_events());

    // A window manager iconifies by unmapping the window; the backend reports
    // it as a zero resize and the engine pauses.
    CHECK(XUnmapWindow(display, xwindow) != 0);
    XSync(display, False);
    const auto minimized_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while ((forwarded.empty() || forwarded.back() != (aurora::WindowSize{0, 0})) &&
           std::chrono::steady_clock::now() < minimized_deadline) {
        if (!window->pump_events()) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(!forwarded.empty());
    if (!forwarded.empty()) {
        CHECK(forwarded.back() == (aurora::WindowSize{0, 0}));
    }
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    // Restoring maps the window again; the engine recreates the swapchain for
    // the restored size.
    CHECK(XMapWindow(display, xwindow) != 0);
    XSync(display, False);
    CHECK(wait_viewable(display, xwindow));
    const auto restored_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while ((forwarded.empty() || forwarded.back() == (aurora::WindowSize{0, 0})) &&
           std::chrono::steady_clock::now() < restored_deadline) {
        if (!window->pump_events()) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(!forwarded.empty());
    if (!forwarded.empty()) {
        CHECK(forwarded.back() == desc.size);
    }
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    engine->shutdown();
    window->close();
    XCloseDisplay(display);
}
