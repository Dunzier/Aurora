#include "frame_failure.hpp"

#include <string>

#include "harness.hpp"

AURORA_TEST(frame_failure_keeps_the_first_error_verbatim) {
    aurora::detail::FrameFailure failure;
    CHECK(!failure.failed());
    CHECK_STR_EQ(failure.message(), "");

    failure.record("vkQueueSubmit failed: VK_ERROR_DEVICE_LOST");
    CHECK(failure.failed());
    CHECK_STR_EQ(failure.message(), "vkQueueSubmit failed: VK_ERROR_DEVICE_LOST");

    // Later failures must not replace or prefix the original message; the
    // public contract returns the same error until shutdown and initialize.
    failure.record("cannot render after a failed frame: vkQueueSubmit failed");
    CHECK_STR_EQ(failure.message(), "vkQueueSubmit failed: VK_ERROR_DEVICE_LOST");
    failure.record("another failure");
    CHECK_STR_EQ(failure.message(), "vkQueueSubmit failed: VK_ERROR_DEVICE_LOST");
}

AURORA_TEST(frame_failure_uses_a_fallback_for_an_empty_error) {
    aurora::detail::FrameFailure failure;
    failure.record("");
    CHECK(failure.failed());
    CHECK(!failure.message().empty());
}

AURORA_TEST(frame_failure_clear_resets_the_latch) {
    aurora::detail::FrameFailure failure;
    failure.record("first");
    failure.clear();
    CHECK(!failure.failed());
    CHECK_STR_EQ(failure.message(), "");

    failure.record("second");
    CHECK(failure.failed());
    CHECK_STR_EQ(failure.message(), "second");
}
