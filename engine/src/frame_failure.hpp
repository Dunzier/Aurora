#pragma once

#include <string>

namespace aurora::detail {

// Holds the first failure that stopped rendering. Recording an already-failed
// latch is a no-op, so every later frame can return the original message
// verbatim and the error string never grows a prefix per frame.
class FrameFailure {
public:
    void record(const std::string& error) {
        if (failed_) {
            return;
        }
        failed_ = true;
        message_ = error.empty() ? "an unknown rendering failure stopped the frame" : error;
    }

    [[nodiscard]] bool failed() const noexcept {
        return failed_;
    }

    [[nodiscard]] const std::string& message() const noexcept {
        return message_;
    }

    void clear() noexcept {
        failed_ = false;
        message_.clear();
    }

private:
    bool failed_ = false;
    std::string message_;
};

}  // namespace aurora::detail
