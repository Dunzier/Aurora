#include "app.hpp"

#include <aurora/window.hpp>

#include <cstddef>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "harness.hpp"

namespace {

struct WindowTrace {
    std::vector<bool> pump_results{false};
    std::vector<aurora::WindowSize> resizes;
    int pump_calls = 0;
    int close_calls = 0;
    bool resize_callback_registered = false;
};

class FakeWindow final : public aurora::Window {
public:
    explicit FakeWindow(WindowTrace& trace) : trace_(&trace) {}

    bool pump_events() override {
        const auto index = static_cast<std::size_t>(trace_->pump_calls);
        const bool running =
            index < trace_->pump_results.size() ? trace_->pump_results[index] : false;
        if (index < trace_->resizes.size() && resize_callback_) {
            resize_callback_(trace_->resizes[index]);
        }
        ++trace_->pump_calls;
        return running;
    }

    aurora::WindowSize size() const override {
        return {320, 200};
    }

    aurora::NativeWindowHandle native_handle() const override {
        return {aurora::NativeWindowKind::Win32, 0};
    }

    void set_resize_callback(ResizeCallback callback) override {
        trace_->resize_callback_registered = true;
        resize_callback_ = std::move(callback);
    }

    void close() override {
        ++trace_->close_calls;
    }

private:
    WindowTrace* trace_;
    ResizeCallback resize_callback_;
};

}  // namespace

AURORA_TEST(viewer_returns_zero_after_normal_close) {
    WindowTrace trace;
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(
        [&trace](std::string&) -> std::unique_ptr<aurora::Window> {
            return std::make_unique<FakeWindow>(trace);
        },
        logger);

    CHECK_EQ(exit_code, 0);
    CHECK_EQ(trace.pump_calls, 1);
    CHECK_EQ(trace.close_calls, 1);
}

AURORA_TEST(viewer_returns_non_zero_when_window_creation_fails) {
    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(
        [](std::string& error) -> std::unique_ptr<aurora::Window> {
            error = "no display available";
            return nullptr;
        },
        logger);

    CHECK_EQ(exit_code, 1);
    CHECK(output.str().find("no display available") != std::string::npos);
}

AURORA_TEST(viewer_logs_resize_notifications) {
    WindowTrace trace;
    trace.pump_results = {true, false};
    trace.resizes = {aurora::WindowSize{640, 480}};

    std::ostringstream output;
    aurora::Logger logger(output);

    const int exit_code = aurora::viewer::run(
        [&trace](std::string&) -> std::unique_ptr<aurora::Window> {
            return std::make_unique<FakeWindow>(trace);
        },
        logger);

    CHECK_EQ(exit_code, 0);
    CHECK(trace.resize_callback_registered);
    CHECK(output.str().find("resized to 640x480") != std::string::npos);
}
