#include "gpu_timing.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "vulkan_common.hpp"

namespace aurora::detail {
namespace {

std::uint32_t timestamp_valid_bits(VkPhysicalDevice physical_device, std::uint32_t queue_family) {
    const std::vector<VkQueueFamilyProperties> families = queue_family_properties(physical_device);
    return queue_family < families.size() ? families[queue_family].timestampValidBits : 0;
}

}  // namespace

void GpuTimingAccumulator::add_frame(double total_ms, std::span<const GpuPassTiming> passes) {
    Sample& sample = samples_[next_];
    sample.total_ms = total_ms;
    sample.passes.assign(passes.begin(), passes.end());
    next_ = (next_ + 1) % kGpuTimingWindow;
    count_ = std::min<std::size_t>(count_ + 1, kGpuTimingWindow);
}

GpuTiming GpuTimingAccumulator::snapshot() const {
    GpuTiming snapshot;
    if (!supported_ || count_ == 0) {
        return snapshot;
    }
    snapshot.available = true;

    struct PassTotal {
        double milliseconds = 0.0;
        std::size_t frames = 0;
    };
    std::vector<PassTotal> totals;
    double total = 0.0;
    const std::size_t oldest = (next_ + kGpuTimingWindow - count_) % kGpuTimingWindow;
    for (std::size_t offset = 0; offset < count_; ++offset) {
        const Sample& sample = samples_[(oldest + offset) % kGpuTimingWindow];
        total += sample.total_ms;
        for (const GpuPassTiming& pass : sample.passes) {
            const auto existing = std::find_if(
                snapshot.passes.begin(), snapshot.passes.end(),
                [&pass](const GpuPassTiming& entry) { return entry.name == pass.name; });
            std::size_t index = 0;
            if (existing == snapshot.passes.end()) {
                index = snapshot.passes.size();
                snapshot.passes.push_back({pass.name, 0.0});
                totals.push_back(PassTotal{});
            } else {
                index = static_cast<std::size_t>(existing - snapshot.passes.begin());
            }
            totals[index].milliseconds += pass.milliseconds;
            ++totals[index].frames;
        }
    }

    snapshot.total_milliseconds = total / static_cast<double>(count_);
    for (std::size_t index = 0; index < snapshot.passes.size(); ++index) {
        snapshot.passes[index].milliseconds =
            totals[index].milliseconds / static_cast<double>(totals[index].frames);
    }
    return snapshot;
}

bool GpuTimingRecorder::create(VkPhysicalDevice physical_device, VkDevice device,
                               std::uint32_t queue_family) noexcept {
    destroy(device);
    if (physical_device == VK_NULL_HANDLE || device == VK_NULL_HANDLE) {
        return false;
    }

    const std::uint32_t valid_bits = timestamp_valid_bits(physical_device, queue_family);
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physical_device, &properties);
    if (valid_bits == 0 || !(properties.limits.timestampPeriod > 0.0F)) {
        return false;
    }

    VkQueryPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    pool_info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    pool_info.queryCount = kFramesInFlight * kQueriesPerFrame;
    if (vkCreateQueryPool(device, &pool_info, nullptr, &pool_) != VK_SUCCESS) {
        pool_ = VK_NULL_HANDLE;
        return false;
    }

    timestamp_period_ = static_cast<double>(properties.limits.timestampPeriod);
    // Some queues keep fewer than 64 timestamp bits; the undefined high bits
    // must be masked before the difference means anything.
    timestamp_mask_ = valid_bits >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << valid_bits) - 1;
    accumulator_.set_supported(true);
    snapshot_ = accumulator_.snapshot();
    return true;
}

void GpuTimingRecorder::destroy(VkDevice device) noexcept {
    if (device != VK_NULL_HANDLE && pool_ != VK_NULL_HANDLE) {
        vkDestroyQueryPool(device, pool_, nullptr);
    }
    pool_ = VK_NULL_HANDLE;
    timestamp_period_ = 0.0;
    timestamp_mask_ = 0;
    for (std::size_t slot = 0; slot < kFramesInFlight; ++slot) {
        pending_names_[slot].clear();
        pending_[slot] = false;
    }
    accumulator_ = GpuTimingAccumulator{};
    snapshot_ = GpuTiming{};
}

PassQueryRange GpuTimingRecorder::begin_frame(VkCommandBuffer command_buffer, std::uint32_t slot,
                                              std::span<const PlannedPass> passes) noexcept {
    if (pool_ == VK_NULL_HANDLE || command_buffer == VK_NULL_HANDLE || slot >= kFramesInFlight) {
        return {};
    }

    const std::uint32_t first_query = slot * kQueriesPerFrame;
    vkCmdResetQueryPool(command_buffer, pool_, first_query, kQueriesPerFrame);
    vkCmdWriteTimestamp2(command_buffer, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, pool_, first_query);

    pending_[slot] = true;
    std::vector<std::string>& names = pending_names_[slot];
    names.clear();
    if (passes.size() > kMaxPassesPerFrame) {
        // The slot's query range cannot hold every pass; keep the frame total.
        return {};
    }
    names.reserve(passes.size());
    for (const PlannedPass& pass : passes) {
        names.push_back(pass.name);
    }
    return PassQueryRange{pool_, first_query + 2};
}

void GpuTimingRecorder::end_frame(VkCommandBuffer command_buffer, std::uint32_t slot) noexcept {
    if (pool_ == VK_NULL_HANDLE || command_buffer == VK_NULL_HANDLE || slot >= kFramesInFlight) {
        return;
    }
    vkCmdWriteTimestamp2(command_buffer, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, pool_,
                         slot * kQueriesPerFrame + 1);
}

void GpuTimingRecorder::discard_frame(std::uint32_t slot) noexcept {
    if (slot < kFramesInFlight) {
        pending_[slot] = false;
        pending_names_[slot].clear();
    }
}

void GpuTimingRecorder::collect(VkDevice device, std::uint32_t slot) noexcept {
    if (device == VK_NULL_HANDLE || pool_ == VK_NULL_HANDLE || slot >= kFramesInFlight ||
        !pending_[slot]) {
        return;
    }
    pending_[slot] = false;

    const std::uint32_t pass_count = static_cast<std::uint32_t>(pending_names_[slot].size());
    const std::uint32_t query_count = 2 + 2 * pass_count;
    std::array<std::uint64_t, kQueriesPerFrame> timestamps{};
    const VkResult result = vkGetQueryPoolResults(
        device, pool_, slot * kQueriesPerFrame, query_count, query_count * sizeof(std::uint64_t),
        timestamps.data(), sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT);
    if (result != VK_SUCCESS) {
        // Not ready despite the fence, or the pool was lost; skip this frame
        // rather than block on it.
        pending_names_[slot].clear();
        return;
    }

    std::vector<GpuPassTiming> passes;
    passes.reserve(pass_count);
    for (std::uint32_t index = 0; index < pass_count; ++index) {
        passes.push_back({pending_names_[slot][index],
                          milliseconds(timestamps[2 + 2 * index], timestamps[3 + 2 * index])});
    }
    pending_names_[slot].clear();
    accumulator_.add_frame(milliseconds(timestamps[0], timestamps[1]), passes);
    snapshot_ = accumulator_.snapshot();
}

double GpuTimingRecorder::milliseconds(std::uint64_t start, std::uint64_t end) const noexcept {
    const std::uint64_t elapsed = (end - start) & timestamp_mask_;
    return static_cast<double>(elapsed) * timestamp_period_ / 1'000'000.0;
}

}  // namespace aurora::detail
