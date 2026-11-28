#include <aurora/engine.hpp>
#include <aurora/window.hpp>

#include <string>

#include "harness.hpp"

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
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);
    CHECK(engine->resize({400, 300}, error) == aurora::EngineStatus::Ok);
    CHECK(engine->render_frame(error) == aurora::EngineStatus::Ok);

    error.clear();
    CHECK(engine->initialize(desc, error) == aurora::EngineStatus::AlreadyInitialized);
    CHECK(!error.empty());

    engine->shutdown();
    engine->shutdown();
    window->close();
}
