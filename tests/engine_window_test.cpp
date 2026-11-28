#include <aurora/engine.hpp>
#include <aurora/window.hpp>

#include <filesystem>
#include <string>

#include "harness.hpp"
#include "win32_test_utils.hpp"

namespace {

constexpr int kFramesPerSize = 3;

}  // namespace

AURORA_TEST(engine_initializes_renders_resizes_and_shuts_down_on_a_win32_window) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora engine test", .size = {320, 240}, .visible = false}, error);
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

    // Timestamps are read after the frame fence, so the snapshot becomes
    // available once a clear frame has completed.
    const aurora::GpuTiming& clear_timing = engine->gpu_timing();
    CHECK(clear_timing.available);
    CHECK(clear_timing.total_milliseconds >= 0.0);
    CHECK_EQ(clear_timing.passes.size(), std::size_t{1});
    if (clear_timing.passes.size() == 1) {
        CHECK_STR_EQ(clear_timing.passes[0].name, "clear");
    }

    const aurora::WindowSize first_resize = aurora::test::resize_win32_window(*window, 500, 400);
    CHECK(first_resize.width > 0 && first_resize.height > 0);
    CHECK(engine->resize(first_resize, error) == aurora::EngineStatus::Ok);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
    }

    const aurora::WindowSize second_resize = aurora::test::resize_win32_window(*window, 400, 300);
    CHECK(second_resize.width > 0 && second_resize.height > 0);
    CHECK(engine->resize(second_resize, error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    // Resize the window without telling the engine so the next acquire or
    // present reports out-of-date and the explicit recovery path runs.
    const aurora::WindowSize untracked_resize =
        aurora::test::resize_win32_window(*window, 640, 480);
    CHECK(untracked_resize.width > 0 && untracked_resize.height > 0);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    error.clear();
    CHECK(engine->initialize(desc, error) == aurora::EngineStatus::AlreadyInitialized);
    CHECK(!error.empty());

    engine->shutdown();
    engine->shutdown();
    window->close();
}

AURORA_TEST(engine_skips_frames_while_the_window_is_minimized) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora minimize test", .size = {320, 240}, .visible = false}, error);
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

    // A negative dimension is invalid host input, not a minimized window.
    error.clear();
    CHECK(engine->resize({-1, 480}, error) == aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());

    CHECK(engine->resize({0, 0}, error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    CHECK(engine->resize(desc.size, error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    engine->shutdown();
    window->close();
}

AURORA_TEST(engine_loads_and_renders_a_scene_on_a_win32_window) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora scene test", .size = {320, 240}, .visible = false}, error);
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
    CHECK_EQ(engine->meshes(scene).size(), std::size_t{1});
    CHECK(engine->active_camera(scene));

    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
    }

    // A synthesized key light makes the imported scene shadow-casting, so its
    // frames carry both stable scene passes.
    const aurora::GpuTiming& scene_timing = engine->gpu_timing();
    CHECK(scene_timing.available);
    CHECK(scene_timing.total_milliseconds >= 0.0);
    CHECK_EQ(scene_timing.passes.size(), std::size_t{2});
    if (scene_timing.passes.size() == 2) {
        CHECK_STR_EQ(scene_timing.passes[0].name, "shadow");
        CHECK_STR_EQ(scene_timing.passes[1].name, "opaque");
    }

    const aurora::WindowSize resized = aurora::test::resize_win32_window(*window, 500, 400);
    CHECK(engine->resize(resized, error) == aurora::EngineStatus::Ok);
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
    }

    error.clear();
    CHECK(engine->render_scene(aurora::SceneHandle{}, error) ==
          aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());

    engine->shutdown();
    CHECK(engine->meshes(scene).empty());
    window->close();
}

AURORA_TEST(engine_survives_a_minimized_surface_without_a_resize_notification) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora minimized surface test", .size = {320, 240}, .visible = false}, error);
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

    // Minimize the window without telling the engine; the surface itself has
    // no drawable area, so frames are skipped until the window is restored.
    const HWND hwnd = reinterpret_cast<HWND>(window->native_handle().value);
    ShowWindow(hwnd, SW_SHOWMINNOACTIVE);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    ShowWindow(hwnd, SW_RESTORE);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
    ShowWindow(hwnd, SW_HIDE);

    engine->shutdown();
    window->close();
}

AURORA_TEST(engine_can_initialize_again_after_shutdown) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora restart test", .size = {320, 240}, .visible = false}, error);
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

    const std::filesystem::path asset =
        std::filesystem::path(AURORA_ASSETS_DIR) / "BoxTextured/glTF-Binary/BoxTextured.glb";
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
        // Render a shadow-casting scene so the recreated depth/shadow images
        // and frame descriptor set are exercised, not just the clear path.
        aurora::SceneHandle scene;
        CHECK(engine->load_scene(asset.string(), scene, error) == aurora::EngineStatus::Ok);
        CHECK(scene);
        for (int frame = 0; frame < kFramesPerSize; ++frame) {
            CHECK(engine->render_scene(scene, error) == aurora::EngineStatus::Ok);
        }
        engine->shutdown();
    }

    engine->shutdown();
    window->close();
}

AURORA_TEST(engine_survives_repeated_open_resize_close_cycles) {
    for (int cycle = 0; cycle < 3; ++cycle) {
        std::string error;
        const auto window = aurora::Window::create(
            {.title = "Aurora cycle test", .size = {320, 240}, .visible = false}, error);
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
        if (status != aurora::EngineStatus::Ok) {
            engine->shutdown();
            window->close();
            return;
        }
        CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

        const aurora::WindowSize resized =
            aurora::test::resize_win32_window(*window, 400 + cycle * 50, 300 + cycle * 50);
        CHECK(resized.width > 0 && resized.height > 0);
        CHECK(engine->resize(resized, error) == aurora::EngineStatus::Ok);
        CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

        CHECK(engine->resize({0, 0}, error) == aurora::EngineStatus::Ok);
        CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
        CHECK(engine->resize(resized, error) == aurora::EngineStatus::Ok);
        CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

        engine->shutdown();
        engine->shutdown();
        window->close();
    }
}
