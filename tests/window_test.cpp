#include <aurora/window.hpp>

#include <cstdlib>
#include <string>

#include "harness.hpp"

AURORA_TEST(create_window_rejects_zero_width) {
    std::string error;
    const auto window = aurora::Window::create({.title = "Aurora test", .size = {0, 720}}, error);

    CHECK(window == nullptr);
    CHECK(!error.empty());
}

AURORA_TEST(create_window_rejects_negative_height) {
    std::string error;
    const auto window = aurora::Window::create({.title = "Aurora test", .size = {320, -1}}, error);

    CHECK(window == nullptr);
    CHECK(!error.empty());
}

#if defined(__linux__)
AURORA_TEST(create_window_reports_missing_display) {
    // Point Xlib at an empty display name so the test behaves the same on a
    // desktop and on a headless machine.
    const char* saved_display = std::getenv("DISPLAY");
    const std::string saved = saved_display != nullptr ? saved_display : std::string();
    unsetenv("DISPLAY");

    std::string error;
    const auto window = aurora::Window::create({.title = "Aurora test", .size = {320, 240}}, error);

    if (saved_display != nullptr) {
        setenv("DISPLAY", saved.c_str(), 1);
    }

    CHECK(window == nullptr);
    CHECK(error.find("display") != std::string::npos);
}
#endif

#if !defined(_WIN32) && !defined(__linux__)
AURORA_TEST(create_window_reports_missing_backend) {
    std::string error;
    const auto window = aurora::Window::create({.title = "Aurora test", .size = {320, 240}}, error);

    CHECK(window == nullptr);
    CHECK(!error.empty());
}
#endif
