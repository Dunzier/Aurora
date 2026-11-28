#include <aurora/window.hpp>

#include "harness.hpp"

AURORA_TEST(create_window_rejects_zero_width) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora test", .size = {0, 720}}, error);

    CHECK(window == nullptr);
    CHECK(!error.empty());
}

AURORA_TEST(create_window_rejects_negative_height) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora test", .size = {320, -1}}, error);

    CHECK(window == nullptr);
    CHECK(!error.empty());
}

#ifndef _WIN32
AURORA_TEST(create_window_reports_missing_backend) {
    std::string error;
    const auto window = aurora::Window::create(
        {.title = "Aurora test", .size = {320, 240}}, error);

    CHECK(window == nullptr);
    CHECK(!error.empty());
}
#endif
