#include <aurora/engine.hpp>

#include <string>

#include "harness.hpp"

AURORA_TEST(engine_initialize_requires_a_native_window) {
    std::string error;
    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    CHECK_STR_EQ(error, "");
    if (engine == nullptr) {
        return;
    }

    const aurora::EngineStatus status = engine->initialize({}, error);

    CHECK(status == aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());
    CHECK(engine->device().name.empty());
    engine->shutdown();
}

AURORA_TEST(engine_initialize_rejects_a_window_from_another_platform) {
#if defined(_WIN32)
    constexpr aurora::NativeWindowKind foreign_kind = aurora::NativeWindowKind::X11;
#else
    constexpr aurora::NativeWindowKind foreign_kind = aurora::NativeWindowKind::Win32;
#endif

    std::string error;
    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        return;
    }

    const aurora::EngineStatus status = engine->initialize(
        {.window = {.kind = foreign_kind, .value = 1}, .size = {320, 240}}, error);

    CHECK(status == aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());
    CHECK(engine->device().name.empty());
    engine->shutdown();
}

#if defined(__linux__)
AURORA_TEST(engine_initialize_rejects_an_x11_handle_without_a_display_connection) {
    std::string error;
    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        return;
    }

    const aurora::EngineStatus status = engine->initialize(
        {.window = {.kind = aurora::NativeWindowKind::X11, .value = 1}, .size = {320, 240}}, error);

    CHECK(status == aurora::EngineStatus::InvalidArgument);
    CHECK(!error.empty());
    CHECK(engine->device().name.empty());
    engine->shutdown();
}
#endif

AURORA_TEST(engine_frame_and_resize_require_initialize) {
    std::string error;
    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        return;
    }

    error = "stale";
    CHECK(engine->render_frame(error) == aurora::EngineStatus::NotInitialized);
    CHECK(!error.empty());

    error = "stale";
    CHECK(engine->resize({640, 480}, error) == aurora::EngineStatus::NotInitialized);
    CHECK(!error.empty());
    engine->shutdown();
}

AURORA_TEST(engine_shutdown_is_idempotent) {
    std::string error;
    const auto engine = aurora::Engine::create(error);
    CHECK(engine != nullptr);
    if (engine == nullptr) {
        return;
    }

    engine->shutdown();
    engine->shutdown();

    CHECK(engine->render_frame(error) == aurora::EngineStatus::NotInitialized);
    CHECK(engine->device().name.empty());
}

AURORA_TEST(engine_names_are_descriptive) {
    CHECK_STR_EQ(aurora::to_string(aurora::EngineStatus::Ok), "ok");
    CHECK_STR_EQ(aurora::to_string(aurora::EngineStatus::VulkanError), "Vulkan error");
    CHECK_STR_EQ(aurora::to_string(aurora::DeviceType::DiscreteGpu), "discrete GPU");
    CHECK_STR_EQ(aurora::to_string(aurora::DeviceType::Cpu), "CPU device");
}
