#include "scene_store.hpp"

namespace aurora::detail {

bool SceneStore::create(std::uint64_t& id, std::string& error) {
    if (next_id_ > kMaxSceneId) {
        error = "the scene ID space is exhausted";
        return false;
    }
    id = next_id_++;
    scenes_.emplace(id, SceneData{});
    return true;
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
