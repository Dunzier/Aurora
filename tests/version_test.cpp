#include <aurora/version.hpp>

#include "harness.hpp"

AURORA_TEST(version_string_reports_release_version) {
    CHECK_STR_EQ(aurora::version_string(), "1.0.0");
    CHECK_STR_EQ(AURORA_VERSION_STRING, "1.0.0");
}
