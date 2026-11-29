#include "app.hpp"
#include "options.hpp"

#include <aurora/engine.hpp>
#include <aurora/window.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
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
    std::string loaded_environment_path;
    aurora::SceneHandle loaded_scene{};
    aurora::SceneHandle rendered_scene{};
    int pump_calls = 0;
    int close_calls = 0;
    int engine_create_calls = 0;
    int initialize_calls = 0;
    int load_calls = 0;
    int environment_load_calls = 0;
    int exposure_calls = 0;
    int environment_intensity_calls = 0;
    int environment_rotation_calls = 0;
    int bloom_calls = 0;
    float exposure = 0.0f;
    float environment_intensity = 0.0f;
    float environment_rotation = 0.0f;
    float bloom_intensity = 0.0f;
    std::uint32_t msaa_samples = 0;
    int scene_render_calls = 0;
    int resize_calls = 0;
    int msaa_calls = 0;
    int shutdown_calls = 0;
    bool resize_callback_registered = false;
    aurora::EngineDesc init_desc{};
    std::vector<aurora::WindowSize> engine_resizes;
    bool fail_engine_create = false;
    std::string engine_create_error = "no engine backend";
    aurora::EngineStatus initialize_status = aurora::EngineStatus::Ok;
    aurora::EngineStatus load_status = aurora::EngineStatus::Ok;
    aurora::EngineStatus environment_load_status = aurora::EngineStatus::Ok;
    aurora::EngineStatus scene_render_status = aurora::EngineStatus::Ok;
    aurora::EngineStatus resize_status = aurora::EngineStatus::Ok;
    aurora::EngineStatus msaa_status = aurora::EngineStatus::Ok;
    aurora::EngineStatus bloom_status = aurora::EngineStatus::Ok;
    std::string initialize_error = "initialize refused";
    std::string load_error = "scene asset is invalid";
    std::string environment_load_error = "environment asset is invalid";
    std::string scene_render_error = "device lost";
    std::string resize_error = "resize refused";
    std::string msaa_error = "sample count refused";
    std::string bloom_error = "bloom setting refused";
    aurora::DeviceInfo device{.name = "Aurora Test Device",
                              .type = aurora::DeviceType::DiscreteGpu};
    aurora::GpuTiming gpu_timing;
    aurora::NodeHandle camera_node{};
    bool has_active_camera = true;
    aurora::Transform camera_world{};
    std::vector<aurora::Transform> written_worlds;
    int world_read_calls = 0;
    aurora::EngineStatus world_read_status = aurora::EngineStatus::Ok;
    aurora::EngineStatus world_write_status = aurora::EngineStatus::Ok;
    std::string world_read_error = "camera transform unavailable";
    std::string world_write_error = "camera transform refused";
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
constexpr char kEnvironmentPath[] = "assets/test-sky.hdr";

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

    aurora::WindowSize size() const noexcept override {
        return kTestWindowSize;
    }

    bool set_size(aurora::WindowSize, std::string& error) override {
        error = "the viewer test window does not resize";
        return false;
    }

    aurora::NativeWindowHandle native_handle() const noexcept override {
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

    void close() noexcept override {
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

    aurora::EngineStatus set_msaa_samples(std::uint32_t samples, std::string& error) override {
        ++trace_->msaa_calls;
        trace_->msaa_samples = samples;
        trace_->events.push_back("engine.set_msaa_samples");
        if (trace_->msaa_status != aurora::EngineStatus::Ok) {
            error = trace_->msaa_error;
        }
        return trace_->msaa_status;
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
        trace_->camera_node = {};
        if (create_node(scene, {}, trace_->camera_node, error) != aurora::EngineStatus::Ok) {
            return aurora::EngineStatus::NotInitialized;
        }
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

    aurora::EngineStatus set_scene_exposure(aurora::SceneHandle, float exposure,
                                            std::string&) override {
        ++trace_->exposure_calls;
        trace_->exposure = exposure;
        trace_->events.push_back("engine.set_scene_exposure");
        return aurora::EngineStatus::Ok;
    }

    aurora::EngineStatus set_scene_environment_intensity(aurora::SceneHandle, float intensity,
                                                         std::string&) override {
        ++trace_->environment_intensity_calls;
        trace_->environment_intensity = intensity;
        trace_->events.push_back("engine.set_scene_environment_intensity");
        return aurora::EngineStatus::Ok;
    }

    aurora::EngineStatus set_scene_environment_rotation(aurora::SceneHandle, float rotation,
                                                        std::string&) override {
        ++trace_->environment_rotation_calls;
        trace_->environment_rotation = rotation;
        trace_->events.push_back("engine.set_scene_environment_rotation");
        return aurora::EngineStatus::Ok;
    }

    aurora::EngineStatus set_scene_bloom_intensity(aurora::SceneHandle, float intensity,
                                                   std::string& error) override {
        ++trace_->bloom_calls;
        trace_->bloom_intensity = intensity;
        trace_->events.push_back("engine.set_scene_bloom_intensity");
        if (trace_->bloom_status != aurora::EngineStatus::Ok) {
            error = trace_->bloom_error;
        }
        return trace_->bloom_status;
    }

    aurora::EngineStatus load_environment(aurora::SceneHandle, std::string_view path,
                                          aurora::EnvironmentHandle& environment,
                                          std::string& error) override {
        ++trace_->environment_load_calls;
        trace_->loaded_environment_path = std::string(path);
        trace_->events.push_back("engine.load_environment");
        environment = {};
        if (trace_->environment_load_status != aurora::EngineStatus::Ok) {
            error = trace_->environment_load_error;
        }
        return trace_->environment_load_status;
    }

    [[nodiscard]] aurora::NodeHandle active_camera(aurora::SceneHandle) const noexcept override {
        return trace_->has_active_camera ? trace_->camera_node : aurora::NodeHandle{};
    }

    aurora::EngineStatus node_world_transform(aurora::SceneHandle, aurora::NodeHandle,
                                              aurora::Transform& transform,
                                              std::string& error) override {
        ++trace_->world_read_calls;
        trace_->events.push_back("engine.node_world_transform");
        if (trace_->world_read_status != aurora::EngineStatus::Ok) {
            error = trace_->world_read_error;
            return trace_->world_read_status;
        }
        transform = trace_->camera_world;
        return aurora::EngineStatus::Ok;
    }

    aurora::EngineStatus set_node_world_transform(aurora::SceneHandle, aurora::NodeHandle,
                                                  const aurora::Transform& transform,
                                                  std::string& error) override {
        trace_->written_worlds.push_back(transform);
        trace_->events.push_back("engine.set_node_world_transform");
        if (trace_->world_write_status != aurora::EngineStatus::Ok) {
            error = trace_->world_write_error;
            return trace_->world_write_status;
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

// The Viewer's run with the test window title. Tests pass the paths and
// settings they exercise and leave the rest at their defaults.
int run_viewer(
    const aurora::viewer::WindowFactory& window_factory,
    const aurora::viewer::EngineFactory& engine_factory, aurora::Logger& logger,
    std::string_view scene_path = kScenePath, std::string_view environment_path = {},
    const aurora::viewer::SceneSettings& settings = {}, std::uint32_t msaa_samples = 4,
    bool orbit = false,
    aurora::viewer::Clock clock = [] { return std::chrono::steady_clock::now(); }) {
    return aurora::viewer::run(window_factory, engine_factory, scene_path, environment_path,
                               settings, msaa_samples, orbit, kWindowTitle, logger,
                               std::move(clock));
}

// The engine calls every Viewer run makes while it sets the Scene up, before
// the first frame. Tests append the calls a particular run adds.
std::vector<std::string> scene_setup_events() {
    return {"engine.set_msaa_samples",
            "engine.initialize",
            "engine.load_scene",
            "engine.set_scene_exposure",
            "engine.set_scene_environment_intensity",
            "engine.set_scene_environment_rotation",
            "engine.set_scene_bloom_intensity"};
}

// The setup calls, an optional middle, then the steady-state loop and
// shutdown.
std::vector<std::string> expected_run_events(std::vector<std::string> middle = {}) {
    std::vector<std::string> events = scene_setup_events();
    events.insert(events.end(), middle.begin(), middle.end());
    events.insert(events.end(),
                  {"window.title", "engine.render_scene", "engine.shutdown", "window.close"});
    return events;
}

}  // namespace

AURORA_TEST(viewer_options_default_to_the_bundled_showcase_and_environment) {
    const char* argv[] = {"aurora-viewer"};
    const aurora::viewer::Options options = aurora::viewer::parse_options(1, argv);

    CHECK(!options.show_version);
    CHECK_STR_EQ(options.error, "");
    CHECK_STR_EQ(options.scene_path, aurora::viewer::kShowcaseScenePath);
    CHECK_STR_EQ(options.environment_path, aurora::viewer::kShowcaseEnvironmentPath);
    CHECK_EQ(options.msaa_samples, std::uint32_t{4});
    CHECK(!options.scene_supplied);
    CHECK(!options.environment_supplied);
}

AURORA_TEST(viewer_options_accept_each_msaa_sample_count) {
    const auto parse_msaa = [](const char* value) {
        const char* argv[] = {"aurora-viewer", "--msaa", value};
        return aurora::viewer::parse_options(3, argv);
    };

    const aurora::viewer::Options one = parse_msaa("1");
    CHECK_STR_EQ(one.error, "");
    CHECK_EQ(one.msaa_samples, std::uint32_t{1});

    const aurora::viewer::Options two = parse_msaa("2");
    CHECK_STR_EQ(two.error, "");
    CHECK_EQ(two.msaa_samples, std::uint32_t{2});

    const aurora::viewer::Options four = parse_msaa("4");
    CHECK_STR_EQ(four.error, "");
    CHECK_EQ(four.msaa_samples, std::uint32_t{4});

    const aurora::viewer::Options eight = parse_msaa("8");
    CHECK_STR_EQ(eight.error, "");
    CHECK_EQ(eight.msaa_samples, std::uint32_t{8});

    // The option combines with a scene path in either order.
    const char* combined_argv[] = {"aurora-viewer", "--msaa", "2", "my-scene.glb"};
    const aurora::viewer::Options combined = aurora::viewer::parse_options(4, combined_argv);
    CHECK_STR_EQ(combined.error, "");
    CHECK_EQ(combined.msaa_samples, std::uint32_t{2});
    CHECK_STR_EQ(combined.scene_path, "my-scene.glb");
}

AURORA_TEST(viewer_options_reject_invalid_msaa_values) {
    const auto parse_msaa = [](const char* value) {
        const char* argv[] = {"aurora-viewer", "--msaa", value};
        return aurora::viewer::parse_options(3, argv);
    };

    for (const char* invalid : {"0", "3", "16", "abc", "", "-1", "4x"}) {
        const aurora::viewer::Options options = parse_msaa(invalid);
        if (options.error.find("--msaa") == std::string::npos) {
            aurora::test::report_failure(__FILE__, __LINE__,
                                         std::string("--msaa ") + invalid +
                                             " was not rejected with a --msaa error");
        }
    }

    const char* missing_argv[] = {"aurora-viewer", "--msaa"};
    const aurora::viewer::Options missing = aurora::viewer::parse_options(2, missing_argv);
    CHECK(missing.error.find("--msaa") != std::string::npos);

    const char* twice_argv[] = {"aurora-viewer", "--msaa", "1", "--msaa", "2"};
    const aurora::viewer::Options twice = aurora::viewer::parse_options(5, twice_argv);
    CHECK(twice.error.find("only one --msaa") != std::string::npos);
}

AURORA_TEST(viewer_options_accept_one_scene_path_and_the_version_flag) {
    const char* scene_argv[] = {"aurora-viewer", "my-scene.glb"};
    const aurora::viewer::Options scene_options = aurora::viewer::parse_options(2, scene_argv);
    CHECK_STR_EQ(scene_options.error, "");
    CHECK_STR_EQ(scene_options.scene_path, "my-scene.glb");
    CHECK(scene_options.scene_supplied);
    CHECK_STR_EQ(scene_options.environment_path, aurora::viewer::kShowcaseEnvironmentPath);
    CHECK(!scene_options.environment_supplied);

    const char* version_argv[] = {"aurora-viewer", "--version"};
    const aurora::viewer::Options version_options = aurora::viewer::parse_options(2, version_argv);
    CHECK(version_options.show_version);
    CHECK_STR_EQ(version_options.error, "");

    const char* both_argv[] = {"aurora-viewer", "my-scene.glb", "--version"};
    const aurora::viewer::Options both_options = aurora::viewer::parse_options(3, both_argv);
    CHECK(both_options.show_version);
    CHECK_STR_EQ(both_options.scene_path, "my-scene.glb");
}

AURORA_TEST(viewer_options_orbit_the_bundled_showcase_by_default) {
    const char* bundled_argv[] = {"aurora-viewer"};
    const aurora::viewer::Options bundled = aurora::viewer::parse_options(1, bundled_argv);
    CHECK_STR_EQ(bundled.error, "");
    CHECK(!bundled.orbit_supplied);
    CHECK(aurora::viewer::should_orbit(bundled));

    const char* scene_argv[] = {"aurora-viewer", "my-scene.glb"};
    const aurora::viewer::Options scene = aurora::viewer::parse_options(2, scene_argv);
    CHECK_STR_EQ(scene.error, "");
    CHECK(!scene.orbit_supplied);
    CHECK(!aurora::viewer::should_orbit(scene));

    const char* forced_argv[] = {"aurora-viewer", "my-scene.glb", "--orbit"};
    const aurora::viewer::Options forced = aurora::viewer::parse_options(3, forced_argv);
    CHECK_STR_EQ(forced.error, "");
    CHECK(forced.orbit_supplied);
    CHECK(aurora::viewer::should_orbit(forced));

    const char* disabled_argv[] = {"aurora-viewer", "--no-orbit"};
    const aurora::viewer::Options disabled = aurora::viewer::parse_options(2, disabled_argv);
    CHECK_STR_EQ(disabled.error, "");
    CHECK(disabled.orbit_supplied);
    CHECK(!aurora::viewer::should_orbit(disabled));
}

AURORA_TEST(viewer_options_reject_conflicting_orbit_flags) {
    const char* both_argv[] = {"aurora-viewer", "--orbit", "--no-orbit"};
    const aurora::viewer::Options both = aurora::viewer::parse_options(3, both_argv);
    CHECK(both.error.find("only one of --orbit and --no-orbit") != std::string::npos);

    const char* reverse_argv[] = {"aurora-viewer", "--no-orbit", "--orbit"};
    const aurora::viewer::Options reverse = aurora::viewer::parse_options(3, reverse_argv);
    CHECK(reverse.error.find("only one of --orbit and --no-orbit") != std::string::npos);

    // Repeating the same flag is harmless and keeps its meaning.
    const char* twice_on_argv[] = {"aurora-viewer", "--orbit", "--orbit"};
    const aurora::viewer::Options twice_on = aurora::viewer::parse_options(3, twice_on_argv);
    CHECK_STR_EQ(twice_on.error, "");
    CHECK(aurora::viewer::should_orbit(twice_on));

    const char* twice_off_argv[] = {"aurora-viewer", "--no-orbit", "--no-orbit"};
    const aurora::viewer::Options twice_off = aurora::viewer::parse_options(3, twice_off_argv);
    CHECK_STR_EQ(twice_off.error, "");
    CHECK(!aurora::viewer::should_orbit(twice_off));
}

AURORA_TEST(viewer_options_accept_an_environment_path) {
    const char* environment_argv[] = {"aurora-viewer", "--environment", kEnvironmentPath};
    const aurora::viewer::Options environment_options =
        aurora::viewer::parse_options(3, environment_argv);
    CHECK_STR_EQ(environment_options.error, "");
    CHECK_STR_EQ(environment_options.environment_path, kEnvironmentPath);
    CHECK(environment_options.environment_supplied);
    CHECK_STR_EQ(environment_options.scene_path, aurora::viewer::kShowcaseScenePath);
    CHECK(!environment_options.scene_supplied);

    const char* both_argv[] = {"aurora-viewer", "my-scene.glb", "--environment", kEnvironmentPath};
    const aurora::viewer::Options both_options = aurora::viewer::parse_options(4, both_argv);
    CHECK_STR_EQ(both_options.error, "");
    CHECK_STR_EQ(both_options.scene_path, "my-scene.glb");
    CHECK_STR_EQ(both_options.environment_path, kEnvironmentPath);
    CHECK(both_options.scene_supplied);
    CHECK(both_options.environment_supplied);
}

AURORA_TEST(viewer_options_accept_environment_none) {
    const char* argv[] = {"aurora-viewer", "--environment", "none"};
    const aurora::viewer::Options options = aurora::viewer::parse_options(3, argv);

    CHECK_STR_EQ(options.error, "");
    CHECK(options.environment_path.empty());
    CHECK(options.environment_supplied);
}

AURORA_TEST(viewer_options_reject_unknown_flags_and_extra_paths) {
    const char* unknown_argv[] = {"aurora-viewer", "--fast"};
    const aurora::viewer::Options unknown = aurora::viewer::parse_options(2, unknown_argv);
    CHECK(unknown.error.find("unknown option") != std::string::npos);

    const char* extra_argv[] = {"aurora-viewer", "one.glb", "two.glb"};
    const aurora::viewer::Options extra = aurora::viewer::parse_options(3, extra_argv);
    CHECK(extra.error.find("only one scene path") != std::string::npos);
}

AURORA_TEST(viewer_options_reject_an_environment_without_a_value) {
    const char* missing_argv[] = {"aurora-viewer", "--environment"};
    const aurora::viewer::Options missing = aurora::viewer::parse_options(2, missing_argv);
    CHECK(missing.error.find("--environment") != std::string::npos);

    const char* empty_argv[] = {"aurora-viewer", "--environment", ""};
    const aurora::viewer::Options empty = aurora::viewer::parse_options(3, empty_argv);
    CHECK(empty.error.find("--environment") != std::string::npos);

    const char* twice_argv[] = {"aurora-viewer", "--environment", "one.hdr", "--environment",
                                "two.hdr"};
    const aurora::viewer::Options twice = aurora::viewer::parse_options(5, twice_argv);
    CHECK(twice.error.find("only one environment") != std::string::npos);
}

AURORA_TEST(viewer_settings_are_tuned_only_for_the_bundled_showcase_and_environment) {
    const char* bundled_argv[] = {"aurora-viewer"};
    const aurora::viewer::Options bundled = aurora::viewer::parse_options(1, bundled_argv);
    const aurora::viewer::SceneSettings tuned = aurora::viewer::scene_settings(bundled);
    CHECK_NEAR(tuned.exposure, aurora::viewer::kShowcaseSettings.exposure, 1e-6);
    CHECK_NEAR(tuned.environment_intensity, aurora::viewer::kShowcaseSettings.environment_intensity,
               1e-6);
    CHECK_NEAR(tuned.environment_rotation, aurora::viewer::kShowcaseSettings.environment_rotation,
               1e-6);
    CHECK_NEAR(tuned.bloom_intensity, aurora::viewer::kShowcaseSettings.bloom_intensity, 1e-6);
    CHECK(tuned.bloom_intensity > 0.0f);

    const char* scene_argv[] = {"aurora-viewer", "my-scene.glb"};
    const aurora::viewer::SceneSettings scene =
        aurora::viewer::scene_settings(aurora::viewer::parse_options(2, scene_argv));
    CHECK_EQ(scene.exposure, 1.0f);
    CHECK_EQ(scene.environment_intensity, 1.0f);
    CHECK_EQ(scene.environment_rotation, 0.0f);
    CHECK_EQ(scene.bloom_intensity, 0.0f);

    const char* environment_argv[] = {"aurora-viewer", "--environment", kEnvironmentPath};
    const aurora::viewer::SceneSettings environment =
        aurora::viewer::scene_settings(aurora::viewer::parse_options(3, environment_argv));
    CHECK_EQ(environment.exposure, 1.0f);
    CHECK_EQ(environment.environment_intensity, 1.0f);
    CHECK_EQ(environment.environment_rotation, 0.0f);
    CHECK_EQ(environment.bloom_intensity, 0.0f);

    const char* none_argv[] = {"aurora-viewer", "--environment", "none"};
    const aurora::viewer::SceneSettings none =
        aurora::viewer::scene_settings(aurora::viewer::parse_options(3, none_argv));
    CHECK_EQ(none.exposure, 1.0f);
    CHECK_EQ(none.environment_intensity, 1.0f);
    CHECK_EQ(none.environment_rotation, 0.0f);
    CHECK_EQ(none.bloom_intensity, 0.0f);
}

AURORA_TEST(viewer_returns_zero_after_normal_close) {
    RunTrace trace;
    trace.pump_results = {true, false};
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code =
        run_viewer(make_window_factory(trace), make_engine_factory(trace), logger);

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
    CHECK(trace.events == expected_run_events());
}

AURORA_TEST(viewer_passes_the_scene_path_to_the_engine) {
    RunTrace trace;
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code =
        run_viewer(make_window_factory(trace), make_engine_factory(trace), logger);

    CHECK_EQ(exit_code, 0);
    CHECK_STR_EQ(trace.loaded_path, kScenePath);
    CHECK(output.str().find(std::string("scene: ") + std::string(kScenePath)) != std::string::npos);
}

AURORA_TEST(viewer_applies_tuned_settings_and_loads_the_bundled_environment) {
    RunTrace trace;
    trace.pump_results = {true, false};
    std::ostringstream output;
    aurora::Logger logger(output);

    const char* argv[] = {"aurora-viewer"};
    const aurora::viewer::Options options = aurora::viewer::parse_options(1, argv);
    const int exit_code = run_viewer(make_window_factory(trace), make_engine_factory(trace), logger,
                                     options.scene_path, options.environment_path,
                                     aurora::viewer::scene_settings(options));

    CHECK_EQ(exit_code, 0);
    CHECK_STR_EQ(trace.loaded_path, aurora::viewer::kShowcaseScenePath);
    CHECK_STR_EQ(trace.loaded_environment_path, aurora::viewer::kShowcaseEnvironmentPath);
    CHECK_EQ(trace.exposure_calls, 1);
    CHECK_EQ(trace.environment_intensity_calls, 1);
    CHECK_EQ(trace.environment_rotation_calls, 1);
    CHECK_EQ(trace.bloom_calls, 1);
    CHECK_NEAR(trace.exposure, aurora::viewer::kShowcaseSettings.exposure, 1e-6);
    CHECK_NEAR(trace.environment_intensity, aurora::viewer::kShowcaseSettings.environment_intensity,
               1e-6);
    CHECK_NEAR(trace.environment_rotation, aurora::viewer::kShowcaseSettings.environment_rotation,
               1e-6);
    CHECK_NEAR(trace.bloom_intensity, aurora::viewer::kShowcaseSettings.bloom_intensity, 1e-6);
    CHECK(output.str().find(std::string("environment: ") +
                            std::string(aurora::viewer::kShowcaseEnvironmentPath)) !=
          std::string::npos);
    CHECK(trace.events == expected_run_events({"engine.load_environment"}));
}

AURORA_TEST(viewer_applies_the_msaa_sample_count_before_initializing) {
    RunTrace default_trace;
    default_trace.pump_results = {true, false};
    std::ostringstream default_output;
    aurora::Logger default_logger(default_output);

    CHECK_EQ(run_viewer(make_window_factory(default_trace), make_engine_factory(default_trace),
                        default_logger),
             0);
    CHECK_EQ(default_trace.msaa_calls, 1);
    CHECK_EQ(default_trace.msaa_samples, std::uint32_t{4});
    CHECK(default_trace.events == expected_run_events());

    RunTrace one_trace;
    std::ostringstream one_output;
    aurora::Logger one_logger(one_output);
    const char* argv[] = {"aurora-viewer", "--msaa", "1"};
    const aurora::viewer::Options options = aurora::viewer::parse_options(3, argv);
    CHECK_STR_EQ(options.error, "");

    CHECK_EQ(run_viewer(make_window_factory(one_trace), make_engine_factory(one_trace), one_logger,
                        options.scene_path, options.environment_path,
                        aurora::viewer::scene_settings(options), options.msaa_samples),
             0);
    CHECK_EQ(one_trace.msaa_calls, 1);
    CHECK_EQ(one_trace.msaa_samples, std::uint32_t{1});

    // The count must be applied while the engine is still uninitialized.
    const auto msaa_event =
        std::find(one_trace.events.begin(), one_trace.events.end(), "engine.set_msaa_samples");
    const auto initialize_event =
        std::find(one_trace.events.begin(), one_trace.events.end(), "engine.initialize");
    CHECK(msaa_event != one_trace.events.end());
    CHECK(initialize_event != one_trace.events.end());
    CHECK(msaa_event < initialize_event);
}

AURORA_TEST(viewer_returns_non_zero_and_shuts_down_when_the_msaa_sample_count_fails) {
    RunTrace trace;
    trace.msaa_status = aurora::EngineStatus::InvalidArgument;
    trace.msaa_error = "the sample count must be 1, 2, 4, or 8";
    trace.pump_results = {true};

    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code =
        run_viewer(make_window_factory(trace), make_engine_factory(trace), logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("the sample count must be 1, 2, 4, or 8") != std::string::npos);
    CHECK_EQ(trace.msaa_calls, 1);
    CHECK_EQ(trace.initialize_calls, 0);
    CHECK_EQ(trace.load_calls, 0);
    CHECK_EQ(trace.scene_render_calls, 0);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.close_calls, 1);
    CHECK(trace.events ==
          (std::vector<std::string>{"engine.set_msaa_samples", "engine.shutdown", "window.close"}));
}

AURORA_TEST(viewer_orbits_the_active_camera_around_its_focus) {
    RunTrace trace;
    // The first frame writes the authored pose at elapsed zero; the next sixty
    // one-second frames complete one revolution.
    trace.pump_results.assign(61, true);
    trace.pump_results.push_back(false);

    // An authored camera above and to one side of its focus, aimed at it.
    const aurora::Vec3 focus{0.0F, 1.0F, 0.0F};
    const float distance = aurora::viewer::kOrbitFocusDistance;
    constexpr float kElevation = 0.3F;
    constexpr float kAzimuth = -0.6F;
    const aurora::Vec3 authored_relative{distance * std::cos(kElevation) * std::sin(kAzimuth),
                                         distance * std::sin(kElevation),
                                         distance * std::cos(kElevation) * std::cos(kAzimuth)};
    trace.camera_world.translation = focus + authored_relative;
    const aurora::Vec3 authored_forward = (focus - trace.camera_world.translation).normalized();
    trace.camera_world.rotation =
        aurora::Quat::from_axis_angle({0.0F, 1.0F, 0.0F},
                                      std::atan2(-authored_forward.x, -authored_forward.z)) *
        aurora::Quat::from_axis_angle({1.0F, 0.0F, 0.0F}, std::asin(authored_forward.y));
    const aurora::Vec3 aimed = trace.camera_world.rotation.rotate({0.0F, 0.0F, -1.0F}).normalized();
    CHECK_NEAR(aimed.x, authored_forward.x, 1e-5);
    CHECK_NEAR(aimed.y, authored_forward.y, 1e-5);
    CHECK_NEAR(aimed.z, authored_forward.z, 1e-5);

    std::ostringstream output;
    aurora::Logger logger(output);
    std::chrono::steady_clock::time_point now;

    const int exit_code = run_viewer(make_window_factory(trace), make_engine_factory(trace), logger,
                                     kScenePath, {}, {}, 4, true, one_second_per_call(now));

    CHECK_EQ(exit_code, 0);
    CHECK_EQ(trace.world_read_calls, 1);
    CHECK_EQ(trace.written_worlds.size(), std::size_t{61});
    if (trace.written_worlds.size() != 61) {
        return;
    }

    // The first frame keeps the authored azimuth, elevation, radius, and aim.
    const aurora::Transform& first = trace.written_worlds.front();
    CHECK_NEAR(first.translation.x, trace.camera_world.translation.x, 1e-5);
    CHECK_NEAR(first.translation.y, trace.camera_world.translation.y, 1e-5);
    CHECK_NEAR(first.translation.z, trace.camera_world.translation.z, 1e-5);

    // Every frame stays on the authored circle, keeps the elevation, and looks
    // at the focus; each second advances a sixtieth of a revolution.
    constexpr float kRadiansPerSecond = 6.28318530717958647692F / 60.0F;
    for (std::size_t frame = 0; frame < trace.written_worlds.size(); ++frame) {
        const float angle = kRadiansPerSecond * static_cast<float>(frame);
        const aurora::Vec3 expected_relative{
            distance * std::cos(kElevation) * std::sin(kAzimuth + angle),
            distance * std::sin(kElevation),
            distance * std::cos(kElevation) * std::cos(kAzimuth + angle)};
        const aurora::Transform& world = trace.written_worlds[frame];
        CHECK_NEAR(world.translation.x, focus.x + expected_relative.x, 1e-3);
        CHECK_NEAR(world.translation.y, focus.y + expected_relative.y, 1e-3);
        CHECK_NEAR(world.translation.z, focus.z + expected_relative.z, 1e-3);

        const aurora::Vec3 relative = world.translation - focus;
        CHECK_NEAR(relative.length(), distance, 1e-3);
        CHECK_NEAR(std::asin(relative.y / distance), kElevation, 1e-3);

        const aurora::Vec3 forward = world.rotation.rotate({0.0F, 0.0F, -1.0F}).normalized();
        const aurora::Vec3 to_focus = (focus - world.translation).normalized();
        CHECK_NEAR(forward.x, to_focus.x, 1e-5);
        CHECK_NEAR(forward.y, to_focus.y, 1e-5);
        CHECK_NEAR(forward.z, to_focus.z, 1e-5);
    }

    // Sixty elapsed seconds bring the camera back to its authored pose.
    const aurora::Transform& last = trace.written_worlds.back();
    CHECK_NEAR(last.translation.x, first.translation.x, 1e-3);
    CHECK_NEAR(last.translation.y, first.translation.y, 1e-3);
    CHECK_NEAR(last.translation.z, first.translation.z, 1e-3);
}

AURORA_TEST(viewer_does_not_orbit_when_disabled) {
    RunTrace trace;
    trace.pump_results = {true, false};
    trace.camera_world = aurora::Transform{.translation = {0.0F, 0.0F, 5.0F}};

    std::ostringstream output;
    aurora::Logger logger(output);

    CHECK_EQ(run_viewer(make_window_factory(trace), make_engine_factory(trace), logger), 0);
    CHECK_EQ(trace.world_read_calls, 0);
    CHECK(trace.written_worlds.empty());
    CHECK(trace.events == expected_run_events());
}

AURORA_TEST(viewer_does_not_orbit_a_scene_without_an_active_camera) {
    RunTrace trace;
    trace.pump_results = {true, false};
    trace.has_active_camera = false;

    std::ostringstream output;
    aurora::Logger logger(output);

    CHECK_EQ(run_viewer(make_window_factory(trace), make_engine_factory(trace), logger, kScenePath,
                        {}, {}, 4, true),
             0);
    CHECK_EQ(trace.world_read_calls, 0);
    CHECK(trace.written_worlds.empty());
    CHECK_EQ(trace.scene_render_calls, 1);
}

AURORA_TEST(viewer_returns_non_zero_when_the_orbit_camera_cannot_be_read) {
    RunTrace trace;
    trace.pump_results = {true, false};
    trace.world_read_status = aurora::EngineStatus::VulkanError;

    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = run_viewer(make_window_factory(trace), make_engine_factory(trace), logger,
                                     kScenePath, {}, {}, 4, true);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("camera transform unavailable") != std::string::npos);
    CHECK_EQ(trace.world_read_calls, 1);
    CHECK(trace.written_worlds.empty());
    CHECK_EQ(trace.scene_render_calls, 0);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.close_calls, 1);
}

AURORA_TEST(viewer_returns_non_zero_when_the_orbit_camera_cannot_be_set) {
    RunTrace trace;
    trace.pump_results = {true, false};
    trace.world_write_status = aurora::EngineStatus::VulkanError;

    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = run_viewer(make_window_factory(trace), make_engine_factory(trace), logger,
                                     kScenePath, {}, {}, 4, true);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("camera transform refused") != std::string::npos);
    CHECK_EQ(trace.written_worlds.size(), std::size_t{1});
    CHECK_EQ(trace.scene_render_calls, 0);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.close_calls, 1);
}

AURORA_TEST(viewer_applies_neutral_settings_to_user_content) {
    RunTrace trace;
    std::ostringstream output;
    aurora::Logger logger(output);

    const char* argv[] = {"aurora-viewer", "my-scene.glb", "--environment", kEnvironmentPath};
    const aurora::viewer::Options options = aurora::viewer::parse_options(4, argv);
    const int exit_code = run_viewer(make_window_factory(trace), make_engine_factory(trace), logger,
                                     options.scene_path, options.environment_path,
                                     aurora::viewer::scene_settings(options));

    CHECK_EQ(exit_code, 0);
    CHECK_STR_EQ(trace.loaded_path, "my-scene.glb");
    CHECK_STR_EQ(trace.loaded_environment_path, kEnvironmentPath);
    CHECK_EQ(trace.exposure, 1.0f);
    CHECK_EQ(trace.environment_intensity, 1.0f);
    CHECK_EQ(trace.environment_rotation, 0.0f);
    CHECK_EQ(trace.bloom_intensity, 0.0f);
}

AURORA_TEST(viewer_returns_non_zero_and_shuts_down_when_the_bloom_setting_fails) {
    RunTrace trace;
    trace.bloom_status = aurora::EngineStatus::InvalidArgument;
    trace.bloom_error = "bloom intensity must be finite and non-negative";
    trace.pump_results = {true};

    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code =
        run_viewer(make_window_factory(trace), make_engine_factory(trace), logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("bloom intensity must be finite and non-negative") !=
          std::string::npos);
    CHECK_EQ(trace.bloom_calls, 1);
    CHECK_EQ(trace.environment_load_calls, 0);
    CHECK_EQ(trace.scene_render_calls, 0);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.close_calls, 1);
    std::vector<std::string> expected = scene_setup_events();
    expected.insert(expected.end(), {"engine.shutdown", "window.close"});
    CHECK(trace.events == expected);
}

AURORA_TEST(viewer_renders_without_an_environment_when_none_is_requested) {
    RunTrace trace;
    trace.pump_results = {true, false};
    std::ostringstream output;
    aurora::Logger logger(output);

    const char* argv[] = {"aurora-viewer", "--environment", "none"};
    const aurora::viewer::Options options = aurora::viewer::parse_options(3, argv);
    const int exit_code = run_viewer(make_window_factory(trace), make_engine_factory(trace), logger,
                                     options.scene_path, options.environment_path,
                                     aurora::viewer::scene_settings(options));

    CHECK_EQ(exit_code, 0);
    CHECK_EQ(trace.environment_load_calls, 0);
    CHECK(output.str().find("environment: none") != std::string::npos);
    CHECK_EQ(trace.scene_render_calls, 1);
}

AURORA_TEST(viewer_returns_non_zero_and_shuts_down_when_environment_loading_fails) {
    RunTrace trace;
    trace.environment_load_status = aurora::EngineStatus::AssetError;
    trace.environment_load_error = "cannot load environment 'bad.hdr': unsupported format";
    trace.pump_results = {true};

    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = run_viewer(make_window_factory(trace), make_engine_factory(trace), logger,
                                     kScenePath, "bad.hdr");

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("unsupported format") != std::string::npos);
    CHECK_EQ(trace.environment_load_calls, 1);
    CHECK_EQ(trace.scene_render_calls, 0);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.close_calls, 1);
    CHECK(trace.window_titles.empty());
    std::vector<std::string> expected = scene_setup_events();
    expected.insert(expected.end(), {"engine.load_environment", "engine.shutdown", "window.close"});
    CHECK(trace.events == expected);
}

AURORA_TEST(viewer_logs_the_selected_device) {
    RunTrace trace;
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code =
        run_viewer(make_window_factory(trace), make_engine_factory(trace), logger);

    CHECK_EQ(exit_code, 0);
    CHECK(output.str().find("Vulkan device: Aurora Test Device (discrete GPU)") !=
          std::string::npos);
}

AURORA_TEST(viewer_titles_the_window_with_the_selected_device) {
    RunTrace trace;
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code =
        run_viewer(make_window_factory(trace), make_engine_factory(trace), logger);

    CHECK_EQ(exit_code, 0);
    CHECK(trace.window_titles == (std::vector<std::string>{"Aurora test - Aurora Test Device"}));
}

AURORA_TEST(viewer_returns_non_zero_when_window_creation_fails) {
    RunTrace trace;
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = run_viewer(
        [](std::string& error) -> std::unique_ptr<aurora::Window> {
            error = "no display available";
            return nullptr;
        },
        make_engine_factory(trace), logger);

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

    const int exit_code =
        run_viewer(make_window_factory(trace), make_engine_factory(trace), logger);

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

    const int exit_code =
        run_viewer(make_window_factory(trace), make_engine_factory(trace), logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("vkCreateInstance failed") != std::string::npos);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.load_calls, 0);
    CHECK_EQ(trace.scene_render_calls, 0);
    CHECK_EQ(trace.close_calls, 1);
    CHECK(trace.window_titles.empty());
    CHECK(!trace.resize_callback_registered);
    CHECK(trace.events == (std::vector<std::string>{"engine.set_msaa_samples", "engine.initialize",
                                                    "engine.shutdown", "window.close"}));
}

AURORA_TEST(viewer_returns_non_zero_and_shuts_down_when_scene_loading_fails) {
    RunTrace trace;
    trace.load_status = aurora::EngineStatus::AssetError;
    trace.load_error = "cannot load scene 'bad.glb': required extensions are not supported";

    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code =
        run_viewer(make_window_factory(trace), make_engine_factory(trace), logger, "bad.glb");

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("required extensions are not supported") != std::string::npos);
    CHECK_EQ(trace.load_calls, 1);
    CHECK_EQ(trace.scene_render_calls, 0);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.close_calls, 1);
    CHECK(trace.window_titles.empty());
    CHECK(!trace.resize_callback_registered);
    CHECK(trace.events ==
          (std::vector<std::string>{"engine.set_msaa_samples", "engine.initialize",
                                    "engine.load_scene", "engine.shutdown", "window.close"}));
}

AURORA_TEST(viewer_forwards_resizes_to_the_engine_and_logs_them) {
    RunTrace trace;
    trace.pump_results = {true, false};
    trace.window_resizes = {{640, 480}};

    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code =
        run_viewer(make_window_factory(trace), make_engine_factory(trace), logger);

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

    const int exit_code =
        run_viewer(make_window_factory(trace), make_engine_factory(trace), logger);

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

    const int exit_code =
        run_viewer(make_window_factory(trace), make_engine_factory(trace), logger);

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

    const int exit_code =
        run_viewer(make_window_factory(trace), make_engine_factory(trace), logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("vkQueueSubmit failed") != std::string::npos);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.close_calls, 1);
    CHECK(trace.events == expected_run_events());
}

AURORA_TEST(viewer_does_not_log_gpu_timing_before_five_seconds) {
    RunTrace trace;
    trace.pump_results = {true, true, true, false};
    trace.gpu_timing.available = true;

    std::ostringstream output;
    aurora::Logger logger(output);
    std::chrono::steady_clock::time_point now;

    const int exit_code = run_viewer(make_window_factory(trace), make_engine_factory(trace), logger,
                                     kScenePath, {}, {}, 4, false, one_second_per_call(now));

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

    const int exit_code = run_viewer(make_window_factory(trace), make_engine_factory(trace), logger,
                                     kScenePath, {}, {}, 4, false, one_second_per_call(now));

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

    const int exit_code = run_viewer(make_window_factory(trace), make_engine_factory(trace), logger,
                                     kScenePath, {}, {}, 4, false, one_second_per_call(now));

    CHECK_EQ(exit_code, 0);
    CHECK_EQ(count_occurrences(output.str(), "GPU timing: unavailable"), std::size_t{1});
}
