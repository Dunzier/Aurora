#include "frame_graph.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <queue>
#include <vector>

namespace aurora::detail {
namespace {

bool uses_image(const std::vector<ImageUse>& uses, std::uint32_t image) {
    return std::any_of(uses.begin(), uses.end(),
                       [image](const ImageUse& use) { return use.image == image; });
}

// Checks that every declared use refers to an image that exists and wants a
// real layout; a plan built from anything else would emit invalid barriers.
bool validate_uses(std::span<const ImageDesc> images, std::span<const PassDesc> passes,
                   std::string& error) {
    for (const PassDesc& pass : passes) {
        const auto check = [&](const ImageUse& use) {
            if (use.image >= images.size()) {
                error = "pass '" + pass.name + "' uses undeclared image index " +
                        std::to_string(use.image);
                return false;
            }
            if (use.layout == VK_IMAGE_LAYOUT_UNDEFINED) {
                error = "pass '" + pass.name + "' uses image '" + images[use.image].name +
                        "' with an undefined layout";
                return false;
            }
            return true;
        };
        if (!std::all_of(pass.reads.begin(), pass.reads.end(), check) ||
            !std::all_of(pass.writes.begin(), pass.writes.end(), check)) {
            return false;
        }
    }
    return true;
}

// Derives execution order: writers of an image precede its readers, writers
// keep their declaration order, and a stable topological sort keeps the
// declaration order wherever dependencies allow.
bool order_passes(std::span<const ImageDesc> images, std::span<const PassDesc> passes,
                  std::vector<std::uint32_t>& order, std::string& error) {
    const std::size_t count = passes.size();
    std::vector<std::vector<bool>> edges(count, std::vector<bool>(count, false));
    const auto add_edge = [&edges](std::size_t before, std::size_t after) {
        if (before != after) {
            edges[before][after] = true;
        }
    };

    for (std::size_t image = 0; image < images.size(); ++image) {
        const auto image_index = static_cast<std::uint32_t>(image);
        std::vector<std::size_t> writers;
        std::vector<std::size_t> readers;
        for (std::size_t pass = 0; pass < count; ++pass) {
            // A read-modify-write pass depends on the image through its write;
            // counting it as a reader too would order it after itself.
            if (uses_image(passes[pass].writes, image_index)) {
                writers.push_back(pass);
            } else if (uses_image(passes[pass].reads, image_index)) {
                readers.push_back(pass);
            }
        }
        for (const std::size_t writer : writers) {
            for (const std::size_t reader : readers) {
                add_edge(writer, reader);
            }
        }
        for (std::size_t index = 1; index < writers.size(); ++index) {
            add_edge(writers[index - 1], writers[index]);
        }
    }

    std::vector<std::size_t> indegree(count, 0);
    for (std::size_t before = 0; before < count; ++before) {
        for (std::size_t after = 0; after < count; ++after) {
            if (edges[before][after]) {
                ++indegree[after];
            }
        }
    }

    std::priority_queue<std::size_t, std::vector<std::size_t>, std::greater<>> ready;
    for (std::size_t pass = 0; pass < count; ++pass) {
        if (indegree[pass] == 0) {
            ready.push(pass);
        }
    }

    order.clear();
    while (!ready.empty()) {
        const std::size_t pass = ready.top();
        ready.pop();
        order.push_back(static_cast<std::uint32_t>(pass));
        for (std::size_t next = 0; next < count; ++next) {
            if (!edges[pass][next]) {
                continue;
            }
            --indegree[next];
            if (indegree[next] == 0) {
                ready.push(next);
            }
        }
    }

    if (order.size() != count) {
        error = "the frame graph declarations form a dependency cycle";
        return false;
    }
    return true;
}

// The image state after the passes planned so far.
struct ImageState {
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkPipelineStageFlags2 stage = 0;
    VkAccessFlags2 access = 0;
    bool has_prior_use = false;
    bool written = false;
};

// A pass's uses of one image, with reads and writes merged. The executor
// emits one barrier per image before the pass, so two uses of the same image
// must agree on the layout they need.
struct MergedUse {
    std::uint32_t image = 0;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkPipelineStageFlags2 stage = 0;
    VkAccessFlags2 access = 0;
    bool writes = false;
};

bool merge_use(std::vector<MergedUse>& uses, const ImageUse& use, bool writes,
               std::span<const ImageDesc> images, const PassDesc& pass, std::string& error) {
    const auto existing = std::find_if(uses.begin(), uses.end(), [&use](const MergedUse& merged) {
        return merged.image == use.image;
    });
    if (existing == uses.end()) {
        uses.push_back({use.image, use.layout, use.stage, use.access, writes});
        return true;
    }
    if (existing->layout != use.layout) {
        error = "pass '" + pass.name + "' uses image '" + images[use.image].name +
                "' with conflicting layouts";
        return false;
    }
    existing->stage |= use.stage;
    existing->access |= use.access;
    existing->writes = existing->writes || writes;
    return true;
}

// Plans each pass's barriers in execution order: transition the layout, make a
// prior write visible to a read or a later write, and order a write after an
// earlier read. Read-after-read with no layout change needs nothing.
bool plan_barriers(std::span<const ImageDesc> images, std::span<const PassDesc> passes,
                   std::span<const std::uint32_t> order, FramePlan& plan, std::string& error) {
    std::vector<ImageState> states(images.size());
    for (std::size_t index = 0; index < images.size(); ++index) {
        states[index].layout = images[index].initial_layout;
        states[index].stage = images[index].initial_stage;
        states[index].access = images[index].initial_access;
    }

    for (const std::uint32_t index : order) {
        const PassDesc& pass = passes[index];
        std::vector<MergedUse> uses;
        for (const ImageUse& use : pass.reads) {
            if (!merge_use(uses, use, false, images, pass, error)) {
                return false;
            }
        }
        for (const ImageUse& use : pass.writes) {
            if (!merge_use(uses, use, true, images, pass, error)) {
                return false;
            }
        }
        std::sort(uses.begin(), uses.end(), [](const MergedUse& left, const MergedUse& right) {
            return left.image < right.image;
        });

        PlannedPass planned;
        planned.pass_index = index;
        planned.name = pass.name;
        for (const MergedUse& use : uses) {
            ImageState& state = states[use.image];
            const bool transition = state.layout != use.layout;
            const bool hazard = state.has_prior_use && (state.written || use.writes);
            if (transition || hazard) {
                PlannedBarrier barrier;
                barrier.image = use.image;
                barrier.old_layout = state.layout;
                barrier.new_layout = use.layout;
                barrier.src_stage = state.stage;
                barrier.src_access =
                    state.has_prior_use ? (state.written ? state.access : 0) : state.access;
                barrier.dst_stage = use.stage;
                barrier.dst_access = use.access;
                planned.barriers_before.push_back(barrier);
            }
            state.layout = use.layout;
            state.stage = use.stage;
            state.access = use.access;
            state.has_prior_use = true;
            state.written = use.writes;
        }
        plan.passes.push_back(std::move(planned));
    }
    return true;
}

}  // namespace

bool build_frame_plan(std::span<const ImageDesc> images, std::span<const PassDesc> passes,
                      FramePlan& plan, std::string& error) {
    plan = {};
    error.clear();
    if (!validate_uses(images, passes, error)) {
        return false;
    }

    std::vector<std::uint32_t> order;
    if (!order_passes(images, passes, order, error)) {
        return false;
    }
    if (!plan_barriers(images, passes, order, plan, error)) {
        plan = {};
        return false;
    }
    return true;
}

}  // namespace aurora::detail
