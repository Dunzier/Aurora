#include "app.hpp"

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

struct RunTrace {
    std::vector<std::string> events;
    std::vector<bool> pump_results{false};
    std::vector<aurora::WindowSize> window_resizes;
    std::vector<std::string> window_titles;
    int pump_calls = 0;
    int close_calls = 0;
    int engine_create_calls = 0;
    int initialize_calls = 0;
    int render_calls = 0;
    int resize_calls = 0;
    int shutdown_calls = 0;
    bool resize_callback_registered = false;
    aurora::EngineDesc init_desc{};
    std::vector<aurora::WindowSize> engine_resizes;
    bool fail_engine_create = false;
    std::string engine_create_error = "no engine backend";
    aurora::EngineStatus initialize_status = aurora::EngineStatus::Ok;
    aurora::EngineStatus render_status = aurora::EngineStatus::Ok;
    aurora::EngineStatus resize_status = aurora::EngineStatus::Ok;
    std::string initialize_error = "initialize refused";
    std::string render_error = "device lost";
    std::string resize_error = "resize refused";
    aurora::DeviceInfo device{.name = "Aurora Test Device",
                              .type = aurora::DeviceType::DiscreteGpu};
};

constexpr aurora::NativeWindowHandle kTestWindow{aurora::NativeWindowKind::Win32, 0x1234};
constexpr aurora::WindowSize kTestWindowSize{320, 200};
constexpr std::string_view kWindowTitle = "Aurora test";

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
        ++trace_->render_calls;
        trace_->events.push_back("engine.render");
        if (trace_->render_status != aurora::EngineStatus::Ok) {
            error = trace_->render_error;
        }
        return trace_->render_status;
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

    void shutdown() noexcept override {
        ++trace_->shutdown_calls;
        trace_->events.push_back("engine.shutdown");
    }

    [[nodiscard]] const aurora::DeviceInfo& device() const noexcept override {
        return trace_->device;
    }

private:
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

AURORA_TEST(viewer_returns_zero_after_normal_close) {
    RunTrace trace;
    trace.pump_results = {true, false};
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(make_window_factory(trace),
                                              make_engine_factory(trace), kWindowTitle, logger);

    CHECK_EQ(exit_code, 0);
    CHECK_EQ(trace.pump_calls, 2);
    CHECK_EQ(trace.initialize_calls, 1);
    CHECK_EQ(trace.render_calls, 1);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.close_calls, 1);
    CHECK(trace.init_desc.window.kind == kTestWindow.kind);
    CHECK(trace.init_desc.window.value == kTestWindow.value);
    CHECK(trace.init_desc.size == kTestWindowSize);
    CHECK(trace.events ==
          (std::vector<std::string>{"engine.initialize", "window.title", "engine.render",
                                    "engine.shutdown", "window.close"}));
}

AURORA_TEST(viewer_logs_the_selected_device) {
    RunTrace trace;
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(make_window_factory(trace),
                                              make_engine_factory(trace), kWindowTitle, logger);

    CHECK_EQ(exit_code, 0);
    CHECK(output.str().find("Vulkan device: Aurora Test Device (discrete GPU)") !=
          std::string::npos);
}

AURORA_TEST(viewer_titles_the_window_with_the_selected_device) {
    RunTrace trace;
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(make_window_factory(trace),
                                              make_engine_factory(trace), kWindowTitle, logger);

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
        make_engine_factory(trace), kWindowTitle, logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("no display available") != std::string::npos);
    CHECK_EQ(trace.engine_create_calls, 0);
    CHECK_EQ(trace.initialize_calls, 0);
}

AURORA_TEST(viewer_returns_non_zero_when_engine_creation_fails) {
    RunTrace trace;
    trace.fail_engine_create = true;

    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(make_window_factory(trace),
                                              make_engine_factory(trace), kWindowTitle, logger);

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

    const int exit_code = aurora::viewer::run(make_window_factory(trace),
                                              make_engine_factory(trace), kWindowTitle, logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("vkCreateInstance failed") != std::string::npos);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.render_calls, 0);
    CHECK_EQ(trace.close_calls, 1);
    CHECK(trace.window_titles.empty());
    CHECK(!trace.resize_callback_registered);
    CHECK(trace.events ==
          (std::vector<std::string>{"engine.initialize", "engine.shutdown", "window.close"}));
}

AURORA_TEST(viewer_forwards_resizes_to_the_engine_and_logs_them) {
    RunTrace trace;
    trace.pump_results = {true, false};
    trace.window_resizes = {{640, 480}};

    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(make_window_factory(trace),
                                              make_engine_factory(trace), kWindowTitle, logger);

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

    const int exit_code = aurora::viewer::run(make_window_factory(trace),
                                              make_engine_factory(trace), kWindowTitle, logger);

    CHECK_EQ(exit_code, 0);
    CHECK_EQ(trace.resize_calls, 2);
    CHECK(trace.engine_resizes == (std::vector<aurora::WindowSize>{{0, 0}, {320, 200}}));
    CHECK_EQ(trace.render_calls, 1);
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

    const int exit_code = aurora::viewer::run(make_window_factory(trace),
                                              make_engine_factory(trace), kWindowTitle, logger);

    CHECK_EQ(exit_code, 0);
    CHECK(output.str().find("swapchain recreation failed") != std::string::npos);
    CHECK_EQ(trace.render_calls, 1);
    CHECK_EQ(trace.shutdown_calls, 1);
}

AURORA_TEST(viewer_returns_non_zero_and_shuts_down_when_a_frame_fails) {
    RunTrace trace;
    trace.pump_results = {true};
    trace.render_status = aurora::EngineStatus::VulkanError;
    trace.render_error = "vkQueueSubmit failed";

    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(make_window_factory(trace),
                                              make_engine_factory(trace), kWindowTitle, logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("vkQueueSubmit failed") != std::string::npos);
    CHECK_EQ(trace.shutdown_calls, 1);
    CHECK_EQ(trace.close_calls, 1);
    CHECK(trace.events ==
          (std::vector<std::string>{"engine.initialize", "window.title", "engine.render",
                                    "engine.shutdown", "window.close"}));
}
