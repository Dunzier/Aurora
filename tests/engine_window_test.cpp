#include <aurora/engine.hpp>
#include <aurora/window.hpp>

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
    for (int frame = 0; frame < kFramesPerSize; ++frame) {
        CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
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
