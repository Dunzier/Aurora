#include <aurora/version.hpp>

#include "harness.hpp"

AURORA_TEST(version_string_reports_release_version) {
    CHECK_STR_EQ(aurora::version_string(), "0.1.0");
    CHECK_STR_EQ(AURORA_VERSION_STRING, "0.1.0");
}
