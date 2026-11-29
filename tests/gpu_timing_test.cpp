#include "gpu_timing.hpp"

#include <array>
#include <cstddef>
#include <string>

#include "harness.hpp"

namespace {

using aurora::GpuPassTiming;
using aurora::detail::GpuTimingAccumulator;
using aurora::detail::GpuTimingRecorder;

std::array<GpuPassTiming, 1> one_pass(const char* name, double milliseconds) {
    return {GpuPassTiming{name, milliseconds}};
}

}  // namespace

AURORA_TEST(gpu_timing_is_unavailable_without_timestamp_support) {
    GpuTimingAccumulator accumulator;
    accumulator.set_supported(false);
    const auto passes = one_pass("opaque", 2.0);
    accumulator.add_frame(2.0, passes);

    const aurora::GpuTiming snapshot = accumulator.snapshot();
    CHECK(!snapshot.available);
    CHECK_NEAR(snapshot.total_milliseconds, 0.0, 1e-9);
    CHECK(snapshot.passes.empty());
}

AURORA_TEST(gpu_timing_is_unavailable_before_a_frame_completes) {
    GpuTimingAccumulator accumulator;
    accumulator.set_supported(true);

    const aurora::GpuTiming snapshot = accumulator.snapshot();
    CHECK(!snapshot.available);
    CHECK_NEAR(snapshot.total_milliseconds, 0.0, 1e-9);
    CHECK(snapshot.passes.empty());
}

AURORA_TEST(gpu_timing_recorder_reports_unavailable_when_creation_fails) {
    GpuTimingRecorder recorder;
    CHECK(!recorder.create(VK_NULL_HANDLE, VK_NULL_HANDLE, 0));

    const aurora::GpuTiming& snapshot = recorder.snapshot();
    CHECK(!snapshot.available);
    CHECK(snapshot.passes.empty());
}

AURORA_TEST(gpu_timing_averages_total_and_passes_over_completed_frames) {
    GpuTimingAccumulator accumulator;
    accumulator.set_supported(true);
    const std::array<GpuPassTiming, 2> first{
        {GpuPassTiming{"shadow", 1.0}, GpuPassTiming{"opaque", 3.0}}};
    const std::array<GpuPassTiming, 2> second{
        {GpuPassTiming{"shadow", 2.0}, GpuPassTiming{"opaque", 6.0}}};
    accumulator.add_frame(4.0, first);
    accumulator.add_frame(8.0, second);

    const aurora::GpuTiming snapshot = accumulator.snapshot();
    CHECK(snapshot.available);
    CHECK_NEAR(snapshot.total_milliseconds, 6.0, 1e-9);
    CHECK_EQ(snapshot.passes.size(), std::size_t{2});
    if (snapshot.passes.size() != 2) {
        return;
    }
    CHECK_STR_EQ(snapshot.passes[0].name, "shadow");
    CHECK_NEAR(snapshot.passes[0].milliseconds, 1.5, 1e-9);
    CHECK_STR_EQ(snapshot.passes[1].name, "opaque");
    CHECK_NEAR(snapshot.passes[1].milliseconds, 4.5, 1e-9);
}

AURORA_TEST(gpu_timing_averages_only_the_last_sixty_frames) {
    GpuTimingAccumulator accumulator;
    accumulator.set_supported(true);
    const auto fast = one_pass("opaque", 1.0);
    for (int frame = 0; frame < 60; ++frame) {
        accumulator.add_frame(1.0, fast);
    }
    const auto slow = one_pass("opaque", 61.0);
    accumulator.add_frame(61.0, slow);

    const aurora::GpuTiming snapshot = accumulator.snapshot();
    CHECK(snapshot.available);
    // 59 fast frames plus one slow frame; the first fast frame rolled off.
    CHECK_NEAR(snapshot.total_milliseconds, (59.0 * 1.0 + 61.0) / 60.0, 1e-9);
    CHECK_EQ(snapshot.passes.size(), std::size_t{1});
    if (snapshot.passes.size() != 1) {
        return;
    }
    CHECK_STR_EQ(snapshot.passes[0].name, "opaque");
    CHECK_NEAR(snapshot.passes[0].milliseconds, (59.0 * 1.0 + 61.0) / 60.0, 1e-9);
}

AURORA_TEST(gpu_timing_keeps_pass_names_in_first_seen_order) {
    GpuTimingAccumulator accumulator;
    accumulator.set_supported(true);
    // A multisampled scene frame records the stable pass order: shadow,
    // opaque, resolve, bloom, tonemap.
    const std::array<GpuPassTiming, 5> scene_frame{
        {GpuPassTiming{"shadow", 1.0}, GpuPassTiming{"opaque", 3.0}, GpuPassTiming{"resolve", 0.5},
         GpuPassTiming{"bloom", 0.4}, GpuPassTiming{"tonemap", 0.25}}};
    accumulator.add_frame(5.15, scene_frame);
    const auto clear_frame = one_pass("clear", 0.5);
    accumulator.add_frame(0.5, clear_frame);
    const auto shadow_only = one_pass("shadow", 2.0);
    accumulator.add_frame(2.0, shadow_only);

    const aurora::GpuTiming snapshot = accumulator.snapshot();
    CHECK_EQ(snapshot.passes.size(), std::size_t{6});
    if (snapshot.passes.size() != 6) {
        return;
    }
    // Passes keep the order in which they first ran within the window.
    CHECK_STR_EQ(snapshot.passes[0].name, "shadow");
    CHECK_STR_EQ(snapshot.passes[1].name, "opaque");
    CHECK_STR_EQ(snapshot.passes[2].name, "resolve");
    CHECK_STR_EQ(snapshot.passes[3].name, "bloom");
    CHECK_STR_EQ(snapshot.passes[4].name, "tonemap");
    CHECK_STR_EQ(snapshot.passes[5].name, "clear");
    // Each pass averages over the frames that recorded it, so a pass absent
    // from a frame does not dilute its mean.
    CHECK_NEAR(snapshot.passes[0].milliseconds, 1.5, 1e-9);
    CHECK_NEAR(snapshot.passes[1].milliseconds, 3.0, 1e-9);
    CHECK_NEAR(snapshot.passes[2].milliseconds, 0.5, 1e-9);
    CHECK_NEAR(snapshot.passes[3].milliseconds, 0.4, 1e-9);
    CHECK_NEAR(snapshot.passes[4].milliseconds, 0.25, 1e-9);
    CHECK_NEAR(snapshot.passes[5].milliseconds, 0.5, 1e-9);
}
