#include "scene_store.hpp"

#include <atomic>

namespace aurora::detail {
namespace {

// Engines may live on different threads, so the shared counters are atomic.
std::atomic<std::uint64_t>& next_scene_id() noexcept {
    static std::atomic<std::uint64_t> counter{1};
    return counter;
}

std::atomic<std::uint64_t>& next_environment_id() noexcept {
    static std::atomic<std::uint64_t> counter{1};
    return counter;
}

}  // namespace

bool SceneStore::create(std::uint64_t& id, std::string& error) {
    const std::uint64_t value = next_scene_id().fetch_add(1);
    if (value > kMaxSceneId) {
        error = "the scene ID space is exhausted";
        return false;
    }
    id = value;
    scenes_.emplace(id, SceneData{});
    return true;
}

std::uint64_t SceneStore::create_environment_id() noexcept {
    return next_environment_id().fetch_add(1);
}

void SceneStore::erase(std::uint64_t id) noexcept {
    scenes_.erase(id);
}

bool SceneStore::exists(std::uint64_t id) const noexcept {
    return scenes_.find(id) != scenes_.end();
}

SceneData* SceneStore::find(std::uint64_t id) noexcept {
    const auto iterator = scenes_.find(id);
    return iterator == scenes_.end() ? nullptr : &iterator->second;
}

const SceneData* SceneStore::find(std::uint64_t id) const noexcept {
    const auto iterator = scenes_.find(id);
    return iterator == scenes_.end() ? nullptr : &iterator->second;
}

std::vector<std::uint64_t> SceneStore::ids() const {
    std::vector<std::uint64_t> result;
    result.reserve(scenes_.size());
    for (const auto& [id, data] : scenes_) {
        static_cast<void>(data);
        result.push_back(id);
    }
    return result;
}

void SceneStore::clear() noexcept {
    scenes_.clear();
}

}  // namespace aurora::detail
