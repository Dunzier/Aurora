#include <aurora/log.hpp>

#include <iostream>
#include <ostream>

namespace aurora {

std::string_view to_string(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::Debug:
            return "debug";
        case LogLevel::Info:
            return "info";
        case LogLevel::Warning:
            return "warning";
        case LogLevel::Error:
            return "error";
    }
    return "unknown";
}

Logger::Logger() : output_(&std::cout), level_(LogLevel::Info) {}

Logger::Logger(std::ostream& output, LogLevel level) : output_(&output), level_(level) {}

void Logger::set_level(LogLevel level) noexcept {
    level_ = level;
}

LogLevel Logger::level() const noexcept {
    return level_;
}

void Logger::log(LogLevel level, std::string_view message) {
    if (level < level_) {
        return;
    }
    *output_ << '[' << to_string(level) << "] " << message << '\n';
}

void Logger::debug(std::string_view message) {
    log(LogLevel::Debug, message);
}

void Logger::info(std::string_view message) {
    log(LogLevel::Info, message);
}

void Logger::warning(std::string_view message) {
    log(LogLevel::Warning, message);
}

void Logger::error(std::string_view message) {
    log(LogLevel::Error, message);
}

}  // namespace aurora
