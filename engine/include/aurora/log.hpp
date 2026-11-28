#pragma once

#include <iosfwd>
#include <string_view>

namespace aurora {

// Ordered from most to least verbose. A Logger emits only messages whose
// level is at or above its configured minimum.
enum class LogLevel {
    Debug = 0,
    Info = 1,
    Warning = 2,
    Error = 3,
};

[[nodiscard]] std::string_view to_string(LogLevel level) noexcept;

// A minimal levelled logger. It writes one line per message to the supplied
// output stream; the default logger writes to stdout.
class Logger {
public:
    explicit Logger(std::ostream& output, LogLevel level = LogLevel::Info);
    Logger();

    void set_level(LogLevel level) noexcept;
    [[nodiscard]] LogLevel level() const noexcept;

    void log(LogLevel level, std::string_view message);
    void debug(std::string_view message);
    void info(std::string_view message);
    void warning(std::string_view message);
    void error(std::string_view message);

private:
    std::ostream* output_;
    LogLevel level_;
};

}  // namespace aurora
