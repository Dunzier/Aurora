#pragma once

#include <aurora/engine.hpp>

#include <vulkan/vulkan.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "frame_graph.hpp"

namespace aurora::detail {

// The number of completed frames Engine::gpu_timing() averages over.
constexpr std::uint32_t kGpuTimingWindow = 60;

// The rolling average behind Engine::gpu_timing(). It is pure CPU so headless
// tests can drive it without a device.
class GpuTimingAccumulator {
public:
    // False makes every snapshot unavailable, whatever samples arrive.
    void set_supported(bool supported) noexcept {
        supported_ = supported;
    }

    // Adds one completed frame. Frames older than the last kGpuTimingWindow
    // are dropped.
    void add_frame(double total_ms, std::span<const GpuPassTiming> passes);

    // The arithmetic mean over the frames added so far, with each pass
    // averaging over the frames that recorded it and pass entries in
    // first-seen order. Unavailable when unsupported or no frame completed.
    [[nodiscard]] GpuTiming snapshot() const;

private:
    struct Sample {
        double total_ms = 0.0;
        std::vector<GpuPassTiming> passes;
    };

    std::array<Sample, kGpuTimingWindow> samples_{};
    std::size_t next_ = 0;
    std::size_t count_ = 0;
    bool supported_ = false;
};

// Records per-frame and per-pass GPU timestamps into one query pool, with a
// fixed query range per frame-in-flight slot, and keeps the rolling average.
// Results are read with vkGetQueryPoolResults only after the slot's fence has
// signalled, so collection never waits on the GPU.
class GpuTimingRecorder {
public:
    // Must cover the engine's frames in flight; the engine passes its current
    // frame index as the slot.
    static constexpr std::uint32_t kFramesInFlight = 2;
    // A frame graph never plans more passes than this; a frame that does falls
    // back to the frame total alone.
    static constexpr std::uint32_t kMaxPassesPerFrame = 8;
    static constexpr std::uint32_t kQueriesPerFrame = 2 + 2 * kMaxPassesPerFrame;

    GpuTimingRecorder() = default;
    GpuTimingRecorder(const GpuTimingRecorder&) = delete;
    GpuTimingRecorder& operator=(const GpuTimingRecorder&) = delete;
    ~GpuTimingRecorder() = default;

    // Creates the timestamp query pool when the queue family reports timestamp
    // support. Returns false, leaving timing unavailable, when it does not or
    // the pool cannot be created. The device must be idle: create releases any
    // pool left by a previous create.
    [[nodiscard]] bool create(VkPhysicalDevice physical_device, VkDevice device,
                              std::uint32_t queue_family) noexcept;

    // Releases the query pool and forgets every sample. The device must be
    // idle. Safe before create and safe to call more than once.
    void destroy(VkDevice device) noexcept;

    [[nodiscard]] const GpuTiming& snapshot() const noexcept {
        return snapshot_;
    }

    // Starts a frame's timing: resets the slot's queries, writes the frame's
    // start timestamp, and remembers the pass names for collection. Returns
    // the per-pass query range for execute_frame_graph, or a null pool when
    // timing is unavailable or the frame has more passes than the pool holds.
    [[nodiscard]] PassQueryRange begin_frame(VkCommandBuffer command_buffer, std::uint32_t slot,
                                             std::span<const PlannedPass> passes) noexcept;

    // Writes the frame's end timestamp.
    void end_frame(VkCommandBuffer command_buffer, std::uint32_t slot) noexcept;

    // Forgets a frame whose command buffer was never submitted.
    void discard_frame(std::uint32_t slot) noexcept;

    // Reads the slot's completed timestamps and adds the frame to the rolling
    // average. Call only after the slot's fence has signalled; never waits.
    void collect(VkDevice device, std::uint32_t slot) noexcept;

private:
    [[nodiscard]] double milliseconds(std::uint64_t start, std::uint64_t end) const noexcept;

    VkQueryPool pool_ = VK_NULL_HANDLE;
    double timestamp_period_ = 0.0;
    std::uint64_t timestamp_mask_ = 0;
    GpuTimingAccumulator accumulator_;
    GpuTiming snapshot_;
    std::array<std::vector<std::string>, kFramesInFlight> pending_names_{};
    std::array<bool, kFramesInFlight> pending_{};
};

}  // namespace aurora::detail
