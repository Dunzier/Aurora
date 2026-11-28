#include <aurora/log.hpp>

#include <sstream>

#include "harness.hpp"

AURORA_TEST(logger_suppresses_messages_below_min_level) {
    std::ostringstream output;
    aurora::Logger logger(output, aurora::LogLevel::Warning);

    logger.debug("debug message");
    logger.info("info message");

    CHECK_STR_EQ(output.str(), "");
}

AURORA_TEST(logger_writes_messages_at_or_above_min_level) {
    std::ostringstream output;
    aurora::Logger logger(output, aurora::LogLevel::Warning);

    logger.warning("disk is full");
    logger.error("write failed");

    CHECK_STR_EQ(output.str(), "[warning] disk is full\n[error] write failed\n");
}

AURORA_TEST(logger_defaults_to_info_level) {
    std::ostringstream output;
    aurora::Logger logger(output);

    logger.debug("hidden");
    logger.info("visible");

    CHECK_STR_EQ(output.str(), "[info] visible\n");
}

AURORA_TEST(logger_level_can_be_changed) {
    std::ostringstream output;
    aurora::Logger logger(output, aurora::LogLevel::Error);

    logger.set_level(aurora::LogLevel::Debug);
    CHECK(logger.level() == aurora::LogLevel::Debug);

    logger.debug("now visible");
    CHECK_STR_EQ(output.str(), "[debug] now visible\n");
}
