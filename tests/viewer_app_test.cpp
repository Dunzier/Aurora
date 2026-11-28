#include "app.hpp"
#include "options.hpp"

#include <aurora/engine.hpp>
#include <aurora/window.hpp>

#include <chrono>
#include <cstddef>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "harness.hpp"

namespace {

struct RunTrace {
    std::vector<std::string> events;
    std::vector<bool> pump_results{false};
    std::vector<aurora::WindowSize> window_resizes;
    std::vector<std::string> window_titles;
    std::string loaded_path;
    aurora::SceneHandle loaded_scene{};
    aurora::SceneHandle rendered_scene{};
    int pump_calls = 0;
    int close_calls = 0;
    int engine_create_calls = 0;
    int initialize_calls = 0;
    int load_calls = 0;
    int scene_render_calls = 0;
    int resize_calls = 0;
    int shutdown_calls = 0;
    bool resize_callback_registered = false;
    aurora::EngineDesc init_desc{};
    std::vector<aurora::WindowSize> engine_resizes;
    bool fail_engine_create = false;
    std::string engine_create_error = "no engine backend";
    aurora::EngineStatus initialize_status = aurora::EngineStatus::Ok;
    aurora::EngineStatus load_status = aurora::EngineStatus::Ok;
    aurora::EngineStatus scene_render_status = aurora::EngineStatus::Ok;
    aurora::EngineStatus resize_status = aurora::EngineStatus::Ok;
    std::string initialize_error = "initialize refused";
    std::string load_error = "scene asset is invalid";
    std::string scene_render_error = "device lost";
    std::string resize_error = "resize refused";
    aurora::DeviceInfo device{.name = "Aurora Test Device",
                              .type = aurora::DeviceType::DiscreteGpu};
    aurora::GpuTiming gpu_timing;
};

std::size_t count_occurrences(const std::string& text, std::string_view needle) {
    std::size_t count = 0;
    for (std::size_t position = text.find(needle); position != std::string::npos;
         position = text.find(needle, position + needle.size())) {
        ++count;
    }
    return count;
}

aurora::viewer::Clock one_second_per_call(std::chrono::steady_clock::time_point& now) {
    return [&now] {
        now += std::chrono::seconds{1};
        return now;
    };
}

constexpr aurora::NativeWindowHandle kTestWindow{aurora::NativeWindowKind::Win32, 0x1234};
constexpr aurora::WindowSize kTestWindowSize{320, 200};
constexpr std::string_view kWindowTitle = "Aurora test";
constexpr std::string_view kScenePath = "assets/test-scene.glb";

class FakeWindow final : public aurora::Window {
public:
    explicit FakeWindow(RunTrace& trace) : trace_(&trace) {}

    bool pump_events() override {
        const auto index = static_cast<std::size_t>(trace_->pump_calls);
        const bool running =
            index < trace_->pump_results.size() ? trace_->pump_results[index] : false;
        if (index < trace_->window_resizes.size() && resize_callback_) {
            resize_callback_(trace_->window_resizes[index]);
        }
        ++trace_->pump_calls;
        return running;
    }

    aurora::WindowSize size() const override {
        return kTestWindowSize;
    }

    bool set_size(aurora::WindowSize, std::string& error) override {
        error = "the viewer test window does not resize";
        return false;
    }

    aurora::NativeWindowHandle native_handle() const override {
        return kTestWindow;
    }

    void set_title(std::string title) override {
        trace_->window_titles.push_back(std::move(title));
        trace_->events.push_back("window.title");
    }

    void set_resize_callback(ResizeCallback callback) override {
        trace_->resize_callback_registered = true;
        resize_callback_ = std::move(callback);
    }

    void close() override {
        ++trace_->close_calls;
        trace_->events.push_back("window.close");
    }

private:
    RunTrace* trace_;
    ResizeCallback resize_callback_;
};

class FakeEngine final : public aurora::Engine {
public:
    explicit FakeEngine(RunTrace& trace) : trace_(&trace) {}

    aurora::EngineStatus initialize(const aurora::EngineDesc& desc, std::string& error) override {
        ++trace_->initialize_calls;
        trace_->init_desc = desc;
        trace_->events.push_back("engine.initialize");
        if (trace_->initialize_status != aurora::EngineStatus::Ok) {
            error = trace_->initialize_error;
        }
        return trace_->initialize_status;
    }

    aurora::EngineStatus render_frame(std::string& error) override {
        error = "the viewer must render a scene";
        return aurora::EngineStatus::VulkanError;
    }

    aurora::EngineStatus load_scene(std::string_view path, aurora::SceneHandle& scene,
                                    std::string& error) override {
        ++trace_->load_calls;
        trace_->loaded_path = std::string(path);
        trace_->events.push_back("engine.load_scene");
        if (trace_->load_status != aurora::EngineStatus::Ok) {
            scene = {};
            error = trace_->load_error;
            return trace_->load_status;
        }
        scene = {};
        if (create_scene(scene, error) != aurora::EngineStatus::Ok) {
            return aurora::EngineStatus::NotInitialized;
        }
        trace_->loaded_scene = scene;
        return aurora::EngineStatus::Ok;
    }

    aurora::EngineStatus render_scene(aurora::SceneHandle scene, std::string& error) override {
        ++trace_->scene_render_calls;
        trace_->rendered_scene = scene;
        trace_->events.push_back("engine.render_scene");
        if (trace_->scene_render_status != aurora::EngineStatus::Ok) {
            error = trace_->scene_render_error;
        }
        return trace_->scene_render_status;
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

    [[nodiscard]] const aurora::GpuTiming& gpu_timing() const noexcept override {
        return trace_->gpu_timing;
    }

private:
    void shutdown_impl() noexcept override {
        ++trace_->shutdown_calls;
        trace_->events.push_back("engine.shutdown");
    }

    RunTrace* trace_;
};

aurora::viewer::WindowFactory make_window_factory(RunTrace& trace) {
    return [&trace](std::string&) -> std::unique_ptr<aurora::Window> {
        return std::make_unique<FakeWindow>(trace);
    };
}

aurora::viewer::EngineFactory make_engine_factory(RunTrace& trace) {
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

AURORA_TEST(viewer_options_default_to_the_bundled_box_sample) {
    const char* argv[] = {"aurora-viewer"};
    const aurora::viewer::Options options = aurora::viewer::parse_options(1, argv);

    CHECK(!options.show_version);
    CHECK_STR_EQ(options.error, "");
    CHECK_STR_EQ(options.scene_path, "assets/BoxTextured/glTF-Binary/BoxTextured.glb");
}

AURORA_TEST(viewer_options_accept_one_scene_path_and_the_version_flag) {
    const char* scene_argv[] = {"aurora-viewer", "my-scene.glb"};
    const aurora::viewer::Options scene_options = aurora::viewer::parse_options(2, scene_argv);
    CHECK_STR_EQ(scene_options.error, "");
    CHECK_STR_EQ(scene_options.scene_path, "my-scene.glb");

    const char* version_argv[] = {"aurora-viewer", "--version"};
    const aurora::viewer::Options version_options = aurora::viewer::parse_options(2, version_argv);
    CHECK(version_options.show_version);
    CHECK_STR_EQ(version_options.error, "");

    const char* both_argv[] = {"aurora-viewer", "my-scene.glb", "--version"};
    const aurora::viewer::Options both_options = aurora::viewer::parse_options(3, both_argv);
    CHECK(both_options.show_version);
    CHECK_STR_EQ(both_options.scene_path, "my-scene.glb");
}

AURORA_TEST(viewer_options_reject_unknown_flags_and_extra_paths) {
    const char* unknown_argv[] = {"aurora-viewer", "--fast"};
    const aurora::viewer::Options unknown = aurora::viewer::parse_options(2, unknown_argv);
    CHECK(unknown.error.find("unknown option") != std::string::npos);

    const char* extra_argv[] = {"aurora-viewer", "one.glb", "two.glb"};
    const aurora::viewer::Options extra = aurora::viewer::parse_options(3, extra_argv);
    CHECK(extra.error.find("only one scene path") != std::string::npos);
}

AURORA_TEST(viewer_returns_zero_after_normal_close) {
    RunTrace trace;
    trace.pump_results = {true, false};
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(
        make_window_factory(trace), make_engine_factory(trace), kScenePath, kWindowTitle, logger);

    CHECK_EQ(exit_code, 0);
    CHECK_EQ(trace.pump_calls, 2);
    CHECK_EQ(trace.initialize_calls, 1);
    CHECK_EQ(trace.load_calls, 1);
    CHECK_EQ(trace.scene_render_calls, 1);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.close_calls, 1);
    CHECK(trace.init_desc.window.kind == kTestWindow.kind);
    CHECK(trace.init_desc.window.value == kTestWindow.value);
    CHECK(trace.init_desc.size == kTestWindowSize);
    CHECK(trace.rendered_scene == trace.loaded_scene);
    CHECK(trace.loaded_scene);
    CHECK(trace.events ==
          (std::vector<std::string>{"engine.initialize", "engine.load_scene", "window.title",
                                    "engine.render_scene", "engine.shutdown", "window.close"}));
}

AURORA_TEST(viewer_passes_the_scene_path_to_the_engine) {
    RunTrace trace;
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(
        make_window_factory(trace), make_engine_factory(trace), kScenePath, kWindowTitle, logger);

    CHECK_EQ(exit_code, 0);
    CHECK_STR_EQ(trace.loaded_path, kScenePath);
    CHECK(output.str().find(std::string("scene: ") + std::string(kScenePath)) != std::string::npos);
}

AURORA_TEST(viewer_logs_the_selected_device) {
    RunTrace trace;
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(
        make_window_factory(trace), make_engine_factory(trace), kScenePath, kWindowTitle, logger);

    CHECK_EQ(exit_code, 0);
    CHECK(output.str().find("Vulkan device: Aurora Test Device (discrete GPU)") !=
          std::string::npos);
}

AURORA_TEST(viewer_titles_the_window_with_the_selected_device) {
    RunTrace trace;
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(
        make_window_factory(trace), make_engine_factory(trace), kScenePath, kWindowTitle, logger);

    CHECK_EQ(exit_code, 0);
    CHECK(trace.window_titles == (std::vector<std::string>{"Aurora test - Aurora Test Device"}));
}

AURORA_TEST(viewer_returns_non_zero_when_window_creation_fails) {
    RunTrace trace;
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(
        [](std::string& error) -> std::unique_ptr<aurora::Window> {
            error = "no display available";
            return nullptr;
        },
        make_engine_factory(trace), kScenePath, kWindowTitle, logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("no display available") != std::string::npos);
    CHECK_EQ(trace.engine_create_calls, 0);
    CHECK_EQ(trace.initialize_calls, 0);
    CHECK_EQ(trace.load_calls, 0);
}

AURORA_TEST(viewer_returns_non_zero_when_engine_creation_fails) {
    RunTrace trace;
    trace.fail_engine_create = true;

    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(
        make_window_factory(trace), make_engine_factory(trace), kScenePath, kWindowTitle, logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("no engine backend") != std::string::npos);
    CHECK_EQ(trace.initialize_calls, 0);
    CHECK_EQ(trace.shutdown_calls, 0);
    CHECK_EQ(trace.close_calls, 1);
}

AURORA_TEST(viewer_returns_non_zero_and_shuts_down_when_initialization_fails) {
    RunTrace trace;
    trace.initialize_status = aurora::EngineStatus::VulkanError;
    trace.initialize_error = "vkCreateInstance failed: VK_ERROR_INCOMPATIBLE_DRIVER";

    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(
        make_window_factory(trace), make_engine_factory(trace), kScenePath, kWindowTitle, logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("vkCreateInstance failed") != std::string::npos);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.load_calls, 0);
    CHECK_EQ(trace.scene_render_calls, 0);
    CHECK_EQ(trace.close_calls, 1);
    CHECK(trace.window_titles.empty());
    CHECK(!trace.resize_callback_registered);
    CHECK(trace.events ==
          (std::vector<std::string>{"engine.initialize", "engine.shutdown", "window.close"}));
}

AURORA_TEST(viewer_returns_non_zero_and_shuts_down_when_scene_loading_fails) {
    RunTrace trace;
    trace.load_status = aurora::EngineStatus::AssetError;
    trace.load_error = "cannot load scene 'bad.glb': required extensions are not supported";

    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(
        make_window_factory(trace), make_engine_factory(trace), "bad.glb", kWindowTitle, logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("required extensions are not supported") != std::string::npos);
    CHECK_EQ(trace.load_calls, 1);
    CHECK_EQ(trace.scene_render_calls, 0);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.close_calls, 1);
    CHECK(trace.window_titles.empty());
    CHECK(!trace.resize_callback_registered);
    CHECK(trace.events == (std::vector<std::string>{"engine.initialize", "engine.load_scene",
                                                    "engine.shutdown", "window.close"}));
}

AURORA_TEST(viewer_forwards_resizes_to_the_engine_and_logs_them) {
    RunTrace trace;
    trace.pump_results = {true, false};
    trace.window_resizes = {{640, 480}};

    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(
        make_window_factory(trace), make_engine_factory(trace), kScenePath, kWindowTitle, logger);

    CHECK_EQ(exit_code, 0);
    CHECK(output.str().find("window resized to 640x480") != std::string::npos);
    CHECK_EQ(trace.resize_calls, 1);
    CHECK(trace.engine_resizes == (std::vector<aurora::WindowSize>{{640, 480}}));
    CHECK(trace.resize_callback_registered);
}

AURORA_TEST(viewer_pauses_rendering_while_the_window_is_minimized) {
    RunTrace trace;
    trace.pump_results = {true, true, false};
    trace.window_resizes = {{0, 0}, {320, 200}};

    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(
        make_window_factory(trace), make_engine_factory(trace), kScenePath, kWindowTitle, logger);

    CHECK_EQ(exit_code, 0);
    CHECK_EQ(trace.resize_calls, 2);
    CHECK(trace.engine_resizes == (std::vector<aurora::WindowSize>{{0, 0}, {320, 200}}));
    CHECK_EQ(trace.scene_render_calls, 1);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK(output.str().find("window resized to 0x0") != std::string::npos);
}

AURORA_TEST(viewer_logs_a_resize_failure_and_keeps_running) {
    RunTrace trace;
    trace.pump_results = {true, false};
    trace.window_resizes = {{500, 400}};
    trace.resize_status = aurora::EngineStatus::VulkanError;
    trace.resize_error = "swapchain recreation failed";

    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(
        make_window_factory(trace), make_engine_factory(trace), kScenePath, kWindowTitle, logger);

    CHECK_EQ(exit_code, 0);
    CHECK(output.str().find("swapchain recreation failed") != std::string::npos);
    CHECK_EQ(trace.scene_render_calls, 1);
    CHECK_EQ(trace.shutdown_calls, 1);
}

AURORA_TEST(viewer_returns_non_zero_and_shuts_down_when_a_scene_render_fails) {
    RunTrace trace;
    trace.pump_results = {true};
    trace.scene_render_status = aurora::EngineStatus::VulkanError;
    trace.scene_render_error = "vkQueueSubmit failed";

    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(
        make_window_factory(trace), make_engine_factory(trace), kScenePath, kWindowTitle, logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("vkQueueSubmit failed") != std::string::npos);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.close_calls, 1);
    CHECK(trace.events ==
          (std::vector<std::string>{"engine.initialize", "engine.load_scene", "window.title",
                                    "engine.render_scene", "engine.shutdown", "window.close"}));
}

AURORA_TEST(viewer_does_not_log_gpu_timing_before_five_seconds) {
    RunTrace trace;
    trace.pump_results = {true, true, true, false};
    trace.gpu_timing.available = true;

    std::ostringstream output;
    aurora::Logger logger(output);
    std::chrono::steady_clock::time_point now;

    const int exit_code =
        aurora::viewer::run(make_window_factory(trace), make_engine_factory(trace), kScenePath,
                            kWindowTitle, logger, one_second_per_call(now));

    CHECK_EQ(exit_code, 0);
    CHECK_EQ(trace.scene_render_calls, 3);
    CHECK(output.str().find("GPU timing:") == std::string::npos);
}

AURORA_TEST(viewer_logs_the_gpu_timing_snapshot_every_five_seconds) {
    RunTrace trace;
    trace.pump_results = {true, true, true, true, true, true, true, true, true, true, false};
    trace.gpu_timing.available = true;
    trace.gpu_timing.total_milliseconds = 1.5;
    trace.gpu_timing.passes = {{.name = "shadow", .milliseconds = 0.5},
                               {.name = "opaque", .milliseconds = 1.0}};

    std::ostringstream output;
    aurora::Logger logger(output);
    std::chrono::steady_clock::time_point now;

    const int exit_code =
        aurora::viewer::run(make_window_factory(trace), make_engine_factory(trace), kScenePath,
                            kWindowTitle, logger, one_second_per_call(now));

    CHECK_EQ(exit_code, 0);
    CHECK_EQ(trace.scene_render_calls, 10);
    CHECK_EQ(count_occurrences(output.str(), "GPU timing: 1.500 ms total, shadow 0.500 ms, "
                                             "opaque 1.000 ms"),
             std::size_t{2});
}

AURORA_TEST(viewer_logs_an_unavailable_gpu_timing_snapshot) {
    RunTrace trace;
    trace.pump_results = {true, true, true, true, true, false};

    std::ostringstream output;
    aurora::Logger logger(output);
    std::chrono::steady_clock::time_point now;

    const int exit_code =
        aurora::viewer::run(make_window_factory(trace), make_engine_factory(trace), kScenePath,
                            kWindowTitle, logger, one_second_per_call(now));

    CHECK_EQ(exit_code, 0);
    CHECK_EQ(count_occurrences(output.str(), "GPU timing: unavailable"), std::size_t{1});
}
