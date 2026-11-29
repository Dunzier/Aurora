#include "smoke_app.hpp"

#include <aurora/engine.hpp>
#include <aurora/window.hpp>

#include <cstddef>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "harness.hpp"

namespace {

constexpr aurora::NativeWindowHandle kTestWindow{aurora::NativeWindowKind::Win32, 0x1234};
constexpr aurora::WindowSize kInitialWindowSize{320, 200};
// Alternating sizes, the first larger than the initial client area.
constexpr aurora::WindowSize kBurstWindowSizes[] = {
    {960, 720},
    {480, 360},
    {800, 600},
};
constexpr aurora::WindowSize kFinalWindowSize{800, 600};
constexpr aurora::WindowSize kMinimizedWindowSize{0, 0};
constexpr std::string_view kScenePath = "assets/fixtures/solid.glb";

struct SmokeTrace {
    std::vector<std::string> events;
    std::vector<bool> pump_results;
    std::vector<aurora::WindowSize> size_requests;
    std::vector<aurora::WindowSize> engine_resizes;
    std::vector<std::string> loaded_paths;
    aurora::EngineDesc initialize_descs[2]{};
    int pump_calls = 0;
    int set_size_calls = 0;
    int close_calls = 0;
    int engine_create_calls = 0;
    int initialize_calls = 0;
    int load_calls = 0;
    int scene_render_calls = 0;
    int resize_calls = 0;
    int shutdown_calls = 0;
    bool fail_set_size = false;
    std::string set_size_error = "the window manager rejected the resize";
    bool apply_size_request = true;
    // Observed sizes overriding the requested ones, one per set_size call.
    std::vector<aurora::WindowSize> applied_sizes;
    bool fail_engine_create = false;
    std::string engine_create_error = "no engine backend";
    aurora::EngineStatus initialize_status = aurora::EngineStatus::Ok;
    aurora::EngineStatus second_initialize_status = aurora::EngineStatus::Ok;
    aurora::EngineStatus load_status = aurora::EngineStatus::Ok;
    aurora::EngineStatus second_load_status = aurora::EngineStatus::Ok;
    aurora::EngineStatus scene_render_status = aurora::EngineStatus::Ok;
    // A zero-based render call index that fails, or a negative value for none.
    int scene_render_failure_at = -1;
    aurora::EngineStatus resize_status = aurora::EngineStatus::Ok;
    std::string initialize_error = "initialize refused";
    std::string second_initialize_error = "reinitialize refused";
    std::string load_error = "the scene is invalid";
    std::string second_load_error = "the scene is invalid on the second cycle";
    std::string scene_render_error = "device lost";
    std::string resize_error = "resize refused";
    aurora::DeviceInfo device{.name = "Aurora Test Device",
                              .type = aurora::DeviceType::DiscreteGpu};
};

class FakeWindow final : public aurora::Window {
public:
    explicit FakeWindow(SmokeTrace& trace) : trace_(&trace) {}

    bool pump_events() override {
        const auto index = static_cast<std::size_t>(trace_->pump_calls);
        ++trace_->pump_calls;
        return index < trace_->pump_results.size() ? trace_->pump_results[index] : true;
    }

    aurora::WindowSize size() const noexcept override {
        return size_;
    }

    bool set_size(aurora::WindowSize size, std::string& error) override {
        ++trace_->set_size_calls;
        trace_->size_requests.push_back(size);
        trace_->events.push_back("window.set_size");
        if (trace_->fail_set_size) {
            error = trace_->set_size_error;
            return false;
        }
        if (trace_->apply_size_request) {
            const auto index = static_cast<std::size_t>(trace_->set_size_calls - 1);
            if (index < trace_->applied_sizes.size()) {
                size_ = trace_->applied_sizes[index];
            } else {
                size_ = size;
            }
        }
        return true;
    }

    aurora::NativeWindowHandle native_handle() const noexcept override {
        return kTestWindow;
    }

    void set_title(std::string) override {}

    void set_resize_callback(ResizeCallback callback) override {
        resize_callback_ = std::move(callback);
    }

    void close() noexcept override {
        ++trace_->close_calls;
        trace_->events.push_back("window.close");
    }

private:
    SmokeTrace* trace_;
    aurora::WindowSize size_ = kInitialWindowSize;
    ResizeCallback resize_callback_;
};

class FakeEngine final : public aurora::Engine {
public:
    explicit FakeEngine(SmokeTrace& trace) : trace_(&trace) {}

    aurora::EngineStatus initialize(const aurora::EngineDesc& desc, std::string& error) override {
        const int call = trace_->initialize_calls;
        if (call < 2) {
            trace_->initialize_descs[call] = desc;
        }
        ++trace_->initialize_calls;
        trace_->events.push_back("engine.initialize");
        const aurora::EngineStatus status =
            call == 0 ? trace_->initialize_status : trace_->second_initialize_status;
        if (status != aurora::EngineStatus::Ok) {
            error = call == 0 ? trace_->initialize_error : trace_->second_initialize_error;
        }
        return status;
    }

    aurora::EngineStatus render_frame(std::string& error) override {
        error = "the smoke run must render a scene";
        return aurora::EngineStatus::VulkanError;
    }

    aurora::EngineStatus load_scene(std::string_view path, aurora::SceneHandle& scene,
                                    std::string& error) override {
        const int call = trace_->load_calls;
        ++trace_->load_calls;
        trace_->loaded_paths.emplace_back(path);
        trace_->events.push_back("engine.load_scene");
        const aurora::EngineStatus status =
            call == 0 ? trace_->load_status : trace_->second_load_status;
        if (status != aurora::EngineStatus::Ok) {
            scene = {};
            error = call == 0 ? trace_->load_error : trace_->second_load_error;
            return status;
        }
        scene = {};
        if (create_scene(scene, error) != aurora::EngineStatus::Ok) {
            return aurora::EngineStatus::NotInitialized;
        }
        return aurora::EngineStatus::Ok;
    }

    aurora::EngineStatus render_scene(aurora::SceneHandle, std::string& error) override {
        const int call = trace_->scene_render_calls;
        ++trace_->scene_render_calls;
        trace_->events.push_back("engine.render_scene");
        const bool fail = trace_->scene_render_status != aurora::EngineStatus::Ok ||
                          trace_->scene_render_failure_at == call;
        if (fail) {
            error = trace_->scene_render_error;
            return aurora::EngineStatus::VulkanError;
        }
        return aurora::EngineStatus::Ok;
    }

    aurora::EngineStatus resize(aurora::WindowSize size, std::string& error) override {
        ++trace_->resize_calls;
        trace_->engine_resizes.push_back(size);
        trace_->events.push_back("engine.resize");
        if (trace_->resize_status != aurora::EngineStatus::Ok) {
            error = trace_->resize_error;
        }
        return trace_->resize_status;
    }

    [[nodiscard]] const aurora::DeviceInfo& device() const noexcept override {
        return trace_->device;
    }

private:
    void shutdown_impl() noexcept override {
        ++trace_->shutdown_calls;
        trace_->events.push_back("engine.shutdown");
    }

    SmokeTrace* trace_;
};

aurora::smoke::WindowFactory make_window_factory(SmokeTrace& trace) {
    return [&trace](std::string&) -> std::unique_ptr<aurora::Window> {
        return std::make_unique<FakeWindow>(trace);
    };
}

aurora::smoke::EngineFactory make_engine_factory(SmokeTrace& trace) {
    return [&trace](std::string& error) -> std::unique_ptr<aurora::Engine> {
        ++trace.engine_create_calls;
        if (trace.fail_engine_create) {
            error = trace.engine_create_error;
            return nullptr;
        }
        return std::make_unique<FakeEngine>(trace);
    };
}

}  // namespace

AURORA_TEST(smoke_runs_the_full_sequence_and_returns_zero) {
    SmokeTrace trace;
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::smoke::run(make_window_factory(trace), make_engine_factory(trace),
                                             kScenePath, logger);

    CHECK_EQ(exit_code, 0);
    CHECK_EQ(trace.initialize_calls, 2);
    CHECK_EQ(trace.load_calls, 2);
    CHECK(trace.loaded_paths ==
          (std::vector<std::string>{std::string(kScenePath), std::string(kScenePath)}));
    CHECK_EQ(trace.scene_render_calls, 12);
    CHECK_EQ(trace.resize_calls, 5);
    CHECK_EQ(trace.shutdown_calls, 2);
    CHECK_EQ(trace.set_size_calls, 3);
    CHECK_EQ(trace.close_calls, 1);
    CHECK(trace.initialize_descs[0].window.kind == kTestWindow.kind);
    CHECK(trace.initialize_descs[0].window.value == kTestWindow.value);
    CHECK(trace.initialize_descs[0].size == kInitialWindowSize);
    CHECK(trace.initialize_descs[1].size == kFinalWindowSize);
    CHECK(trace.size_requests ==
          (std::vector<aurora::WindowSize>{kBurstWindowSizes[0], kBurstWindowSizes[1],
                                           kBurstWindowSizes[2]}));
    // The burst forwards each observed size, then the smoke run reports the
    // zero size a minimized window has, and finally the restored size.
    CHECK(trace.engine_resizes ==
          (std::vector<aurora::WindowSize>{kBurstWindowSizes[0], kBurstWindowSizes[1],
                                           kBurstWindowSizes[2], kMinimizedWindowSize,
                                           kFinalWindowSize}));
    CHECK(trace.events == (std::vector<std::string>{
                              "engine.initialize",   "engine.load_scene",   "engine.render_scene",
                              "engine.render_scene", "engine.render_scene", "window.set_size",
                              "engine.resize",       "engine.render_scene", "window.set_size",
                              "engine.resize",       "engine.render_scene", "window.set_size",
                              "engine.resize",       "engine.render_scene", "engine.render_scene",
                              "engine.render_scene", "engine.resize",       "engine.render_scene",
                              "engine.resize",       "engine.render_scene", "engine.render_scene",
                              "engine.shutdown",     "engine.initialize",   "engine.load_scene",
                              "engine.render_scene", "engine.shutdown",     "window.close",
                          }));
    CHECK(output.str().find("scene: ") != std::string::npos);
    CHECK(output.str().find("window minimized") != std::string::npos);
    CHECK(output.str().find("window restored") != std::string::npos);
    CHECK(output.str().find("smoke run passed") != std::string::npos);
}

AURORA_TEST(smoke_forwards_the_observed_window_size_to_the_engine) {
    SmokeTrace trace;
    // The window manager adjusts the first request; later requests apply as made.
    trace.applied_sizes = {{760, 570}};
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::smoke::run(make_window_factory(trace), make_engine_factory(trace),
                                             kScenePath, logger);

    CHECK_EQ(exit_code, 0);
    CHECK(trace.size_requests ==
          (std::vector<aurora::WindowSize>{kBurstWindowSizes[0], kBurstWindowSizes[1],
                                           kBurstWindowSizes[2]}));
    CHECK(trace.engine_resizes == (std::vector<aurora::WindowSize>{{760, 570},
                                                                   kBurstWindowSizes[1],
                                                                   kBurstWindowSizes[2],
                                                                   kMinimizedWindowSize,
                                                                   kFinalWindowSize}));
    CHECK(trace.initialize_descs[1].size == kFinalWindowSize);
    CHECK(output.str().find("window resized to 760x570") != std::string::npos);
}

AURORA_TEST(smoke_returns_non_zero_when_window_creation_fails) {
    SmokeTrace trace;
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::smoke::run(
        [](std::string& error) -> std::unique_ptr<aurora::Window> {
            error = "no display available";
            return nullptr;
        },
        make_engine_factory(trace), kScenePath, logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("no display available") != std::string::npos);
    CHECK_EQ(trace.engine_create_calls, 0);
}

AURORA_TEST(smoke_returns_non_zero_when_engine_creation_fails) {
    SmokeTrace trace;
    trace.fail_engine_create = true;
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::smoke::run(make_window_factory(trace), make_engine_factory(trace),
                                             kScenePath, logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("no engine backend") != std::string::npos);
    CHECK_EQ(trace.initialize_calls, 0);
    CHECK_EQ(trace.shutdown_calls, 0);
    CHECK_EQ(trace.close_calls, 1);
}

AURORA_TEST(smoke_returns_non_zero_and_shuts_down_when_initialization_fails) {
    SmokeTrace trace;
    trace.initialize_status = aurora::EngineStatus::VulkanError;
    trace.initialize_error = "vkCreateInstance failed";
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::smoke::run(make_window_factory(trace), make_engine_factory(trace),
                                             kScenePath, logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("vkCreateInstance failed") != std::string::npos);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.load_calls, 0);
    CHECK_EQ(trace.scene_render_calls, 0);
    CHECK_EQ(trace.close_calls, 1);
    CHECK(trace.events ==
          (std::vector<std::string>{"engine.initialize", "engine.shutdown", "window.close"}));
}

AURORA_TEST(smoke_returns_non_zero_and_shuts_down_when_scene_loading_fails) {
    SmokeTrace trace;
    trace.load_status = aurora::EngineStatus::AssetError;
    trace.load_error = "cannot load scene: required extensions are not supported";
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::smoke::run(make_window_factory(trace), make_engine_factory(trace),
                                             kScenePath, logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("required extensions are not supported") != std::string::npos);
    CHECK_EQ(trace.load_calls, 1);
    CHECK_EQ(trace.scene_render_calls, 0);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.close_calls, 1);
    CHECK(trace.events == (std::vector<std::string>{"engine.initialize", "engine.load_scene",
                                                    "engine.shutdown", "window.close"}));
}

AURORA_TEST(smoke_returns_non_zero_when_the_window_closes_during_rendering) {
    SmokeTrace trace;
    trace.pump_results = {false};
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::smoke::run(make_window_factory(trace), make_engine_factory(trace),
                                             kScenePath, logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("the window closed during the smoke run") != std::string::npos);
    CHECK_EQ(trace.scene_render_calls, 0);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.close_calls, 1);
}

AURORA_TEST(smoke_returns_non_zero_when_a_frame_fails) {
    SmokeTrace trace;
    trace.scene_render_status = aurora::EngineStatus::VulkanError;
    trace.scene_render_error = "vkQueueSubmit failed";
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::smoke::run(make_window_factory(trace), make_engine_factory(trace),
                                             kScenePath, logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("vkQueueSubmit failed") != std::string::npos);
    CHECK_EQ(trace.scene_render_calls, 1);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.close_calls, 1);
    CHECK(trace.events ==
          (std::vector<std::string>{"engine.initialize", "engine.load_scene", "engine.render_scene",
                                    "engine.shutdown", "window.close"}));
}

AURORA_TEST(smoke_returns_non_zero_when_the_window_resize_fails) {
    SmokeTrace trace;
    trace.fail_set_size = true;
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::smoke::run(make_window_factory(trace), make_engine_factory(trace),
                                             kScenePath, logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("the window manager rejected the resize") != std::string::npos);
    CHECK_EQ(trace.set_size_calls, 1);
    CHECK_EQ(trace.resize_calls, 0);
    CHECK_EQ(trace.scene_render_calls, 3);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.close_calls, 1);
}

AURORA_TEST(smoke_returns_non_zero_when_the_window_closes_while_waiting_for_the_resize) {
    SmokeTrace trace;
    trace.apply_size_request = false;
    trace.pump_results = {true, true, true, false};
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::smoke::run(make_window_factory(trace), make_engine_factory(trace),
                                             kScenePath, logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("closed while waiting for the resize") != std::string::npos);
    CHECK_EQ(trace.scene_render_calls, 3);
    CHECK_EQ(trace.resize_calls, 0);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.close_calls, 1);
}

AURORA_TEST(smoke_returns_non_zero_when_the_engine_resize_fails) {
    SmokeTrace trace;
    trace.resize_status = aurora::EngineStatus::VulkanError;
    trace.resize_error = "swapchain recreation failed";
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::smoke::run(make_window_factory(trace), make_engine_factory(trace),
                                             kScenePath, logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("swapchain recreation failed") != std::string::npos);
    CHECK_EQ(trace.scene_render_calls, 3);
    CHECK_EQ(trace.resize_calls, 1);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.close_calls, 1);
}

AURORA_TEST(smoke_returns_non_zero_when_the_second_initialization_fails) {
    SmokeTrace trace;
    trace.second_initialize_status = aurora::EngineStatus::VulkanError;
    trace.second_initialize_error = "vkCreateInstance failed on the second cycle";
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::smoke::run(make_window_factory(trace), make_engine_factory(trace),
                                             kScenePath, logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("vkCreateInstance failed on the second cycle") != std::string::npos);
    CHECK_EQ(trace.initialize_calls, 2);
    CHECK_EQ(trace.load_calls, 1);
    CHECK_EQ(trace.scene_render_calls, 11);
    CHECK_EQ(trace.shutdown_calls, 2);
    CHECK_EQ(trace.close_calls, 1);
}

AURORA_TEST(smoke_returns_non_zero_when_the_second_scene_load_fails) {
    SmokeTrace trace;
    trace.second_load_status = aurora::EngineStatus::AssetError;
    trace.second_load_error = "the second load failed";
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::smoke::run(make_window_factory(trace), make_engine_factory(trace),
                                             kScenePath, logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("the second load failed") != std::string::npos);
    CHECK_EQ(trace.initialize_calls, 2);
    CHECK_EQ(trace.load_calls, 2);
    CHECK_EQ(trace.scene_render_calls, 11);
    CHECK_EQ(trace.shutdown_calls, 2);
    CHECK_EQ(trace.close_calls, 1);
}

AURORA_TEST(smoke_returns_non_zero_when_the_frame_reported_as_minimized_fails) {
    SmokeTrace trace;
    // The render after the zero-size report is call 8, following three frames
    // before the burst, one per burst size, and two after the burst.
    trace.scene_render_failure_at = 8;
    trace.scene_render_error = "vkAcquireNextImageKHR failed: VK_ERROR_DEVICE_LOST";
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::smoke::run(make_window_factory(trace), make_engine_factory(trace),
                                             kScenePath, logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("failed to render a frame while minimized") != std::string::npos);
    CHECK(output.str().find("VK_ERROR_DEVICE_LOST") != std::string::npos);
    CHECK_EQ(trace.scene_render_calls, 9);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.close_calls, 1);
}
