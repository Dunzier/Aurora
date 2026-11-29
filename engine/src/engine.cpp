#include <aurora/engine.hpp>

#include <aurora/log.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <utility>
#include <vector>

#include "asset/image.hpp"
#include "asset/loader.hpp"
#include "asset/quaternion.hpp"
#include "scene_store.hpp"
#include "vulkan_engine.hpp"

namespace aurora {
namespace {

std::filesystem::path path_from_utf8(std::string_view text) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}

bool read_file_bytes(const std::filesystem::path& path, std::vector<std::uint8_t>& bytes,
                     std::string& error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "cannot open the file";
        return false;
    }
    bytes.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    if (file.bad()) {
        error = "the file could not be read";
        return false;
    }
    return true;
}

detail::SceneData* find_scene(detail::SceneStore& store, std::uint64_t scene_id) noexcept {
    return scene_id == 0 ? nullptr : store.find(scene_id);
}

const detail::SceneData* find_scene(const detail::SceneStore& store,
                                    std::uint64_t scene_id) noexcept {
    return scene_id == 0 ? nullptr : store.find(scene_id);
}

bool node_belongs_to(const detail::SceneStore& store, std::uint64_t scene_id,
                     std::uint64_t node_value) noexcept {
    if (node_value == 0 || detail::SceneStore::scene_of(node_value) != scene_id) {
        return false;
    }
    const detail::SceneData* data = find_scene(store, scene_id);
    const std::size_t index = detail::SceneStore::node_of(node_value);
    return data != nullptr && index != detail::SceneStore::kInvalidIndex &&
           index < data->data.nodes.size();
}

bool mesh_belongs_to(const detail::SceneStore& store, std::uint64_t scene_id,
                     std::uint64_t mesh_value) noexcept {
    if (mesh_value == 0 || detail::SceneStore::scene_of(mesh_value) != scene_id) {
        return false;
    }
    const detail::SceneData* data = find_scene(store, scene_id);
    return data != nullptr && detail::SceneStore::mesh_of(mesh_value) < data->data.meshes.size();
}

// The world matrix of one node, composed from its local TRS and its parents.
// The parent chain is walked from the node upward; the scene data cannot
// contain parent cycles.
Mat4 node_world_matrix(const detail::SceneData& data, std::size_t index) {
    Mat4 world = data.data.nodes[index].local.matrix();
    int parent = data.data.nodes[index].parent;
    while (parent >= 0 && static_cast<std::size_t>(parent) < data.data.nodes.size()) {
        const asset::LoadedNode& parent_node = data.data.nodes[static_cast<std::size_t>(parent)];
        world = parent_node.local.matrix() * world;
        parent = parent_node.parent;
    }
    return world;
}

// The translation, rotation, and scale a matrix applies, for an affine matrix
// without shear. A zero scale component leaves the rotation as identity.
Transform transform_from_matrix(const Mat4& matrix) {
    Transform result;
    const Vec3 column_0 = matrix[0].xyz();
    const Vec3 column_1 = matrix[1].xyz();
    const Vec3 column_2 = matrix[2].xyz();
    const float scale_x = column_0.length();
    const float scale_y = column_1.length();
    const float scale_z = column_2.length();
    result.translation = matrix[3].xyz();
    result.scale = {scale_x, scale_y, scale_z};
    if (scale_x > 1e-6F && scale_y > 1e-6F && scale_z > 1e-6F) {
        result.rotation = asset::quaternion_from_columns(
            {column_0.x / scale_x, column_0.y / scale_x, column_0.z / scale_x},
            {column_1.x / scale_y, column_1.y / scale_y, column_1.z / scale_y},
            {column_2.x / scale_z, column_2.y / scale_z, column_2.z / scale_z});
    }
    return result;
}

// The stored scene and node index a handle pair refers to, or nullptr with a
// descriptive error.
detail::SceneData* node_scene(detail::SceneStore& store, std::uint64_t scene_value,
                              std::uint64_t node_value, std::size_t& index, std::string& error) {
    detail::SceneData* data = find_scene(store, scene_value);
    if (data == nullptr) {
        error = "invalid scene handle";
        return nullptr;
    }
    if (!node_belongs_to(store, scene_value, node_value)) {
        error = "the node handle is invalid, stale, or belongs to a different scene";
        return nullptr;
    }
    index = detail::SceneStore::node_of(node_value);
    return data;
}

// The stored node the handle pair refers to, or nullptr with a descriptive
// error.
asset::LoadedNode* node_in_scene(detail::SceneStore& store, std::uint64_t scene_value,
                                 std::uint64_t node_value, std::string& error) {
    std::size_t index = 0;
    detail::SceneData* data = node_scene(store, scene_value, node_value, index, error);
    return data == nullptr ? nullptr : &data->data.nodes[index];
}

}  // namespace

std::string_view to_string(EngineStatus status) noexcept {
    switch (status) {
        case EngineStatus::Ok:
            return "ok";
        case EngineStatus::InvalidArgument:
            return "invalid argument";
        case EngineStatus::NotInitialized:
            return "not initialized";
        case EngineStatus::AlreadyInitialized:
            return "already initialized";
        case EngineStatus::UnsupportedPlatform:
            return "unsupported platform";
        case EngineStatus::VulkanError:
            return "Vulkan error";
        case EngineStatus::IoError:
            return "I/O error";
        case EngineStatus::AssetError:
            return "asset error";
    }
    return "unknown engine status";
}

std::string_view to_string(DeviceType type) noexcept {
    switch (type) {
        case DeviceType::Other:
            return "other GPU";
        case DeviceType::IntegratedGpu:
            return "integrated GPU";
        case DeviceType::DiscreteGpu:
            return "discrete GPU";
        case DeviceType::VirtualGpu:
            return "virtual GPU";
        case DeviceType::Cpu:
            return "CPU device";
    }
    return "unknown device type";
}

EngineStatus Engine::set_msaa_samples(std::uint32_t samples, std::string& error) {
    error.clear();
    if (samples != 1 && samples != 2 && samples != 4 && samples != 8) {
        error = "the sample count must be 1, 2, 4, or 8";
        return EngineStatus::InvalidArgument;
    }
    error = "this engine backend cannot change the sample count";
    return EngineStatus::UnsupportedPlatform;
}

std::uint32_t Engine::msaa_samples() const noexcept {
    return 1;
}

Engine::Engine() : scenes_(std::make_unique<detail::SceneStore>()) {}

Engine::~Engine() = default;

void Engine::shutdown() noexcept {
    release_all_scenes();
    shutdown_impl();
}

EngineStatus Engine::create_scene(SceneHandle& scene, std::string& error) {
    error.clear();
    scene = SceneHandle{};
    std::uint64_t id = 0;
    if (!scenes_->create(id, error)) {
        return EngineStatus::InvalidArgument;
    }
    scene = SceneHandle{id};
    return EngineStatus::Ok;
}

EngineStatus Engine::destroy_scene(SceneHandle scene, std::string& error) {
    error.clear();
    if (scene.value_ == 0 || !scenes_->exists(scene.value_)) {
        error = "invalid scene handle";
        return EngineStatus::InvalidArgument;
    }
    release_scene(scene.value_);
    scenes_->erase(scene.value_);
    return EngineStatus::Ok;
}

EngineStatus Engine::set_scene_exposure(SceneHandle scene, float exposure, std::string& error) {
    error.clear();
    detail::SceneData* data = find_scene(*scenes_, scene.value_);
    if (data == nullptr) {
        error = "invalid scene handle";
        return EngineStatus::InvalidArgument;
    }
    if (!std::isfinite(exposure) || exposure <= 0.0f) {
        error = "exposure must be finite and greater than zero";
        return EngineStatus::InvalidArgument;
    }
    data->exposure = exposure;
    return EngineStatus::Ok;
}

EngineStatus Engine::set_scene_bloom_intensity(SceneHandle scene, float intensity,
                                               std::string& error) {
    error.clear();
    detail::SceneData* data = find_scene(*scenes_, scene.value_);
    if (data == nullptr) {
        error = "invalid scene handle";
        return EngineStatus::InvalidArgument;
    }
    if (!std::isfinite(intensity) || intensity < 0.0f) {
        error = "bloom intensity must be finite and non-negative";
        return EngineStatus::InvalidArgument;
    }
    data->bloom_intensity = intensity;
    return EngineStatus::Ok;
}

EngineStatus Engine::load_environment(SceneHandle scene, std::string_view path,
                                      EnvironmentHandle& environment, std::string& error) {
    error.clear();
    environment = EnvironmentHandle{};
    if (path.empty()) {
        error = "environment path is empty";
        return EngineStatus::InvalidArgument;
    }
    detail::SceneData* data = find_scene(*scenes_, scene.value_);
    if (data == nullptr) {
        error = "invalid scene handle";
        return EngineStatus::InvalidArgument;
    }
    if (!is_initialized()) {
        error = "load_environment requires initialize";
        return EngineStatus::NotInitialized;
    }

    std::vector<std::uint8_t> bytes;
    std::string read_error;
    if (!read_file_bytes(path_from_utf8(path), bytes, read_error)) {
        error = "cannot load environment '" + std::string(path) + "': " + read_error;
        return EngineStatus::IoError;
    }

    asset::FloatImage image;
    std::string decode_error;
    if (!asset::decode_hdr(bytes, image, decode_error)) {
        error = "cannot load environment '" + std::string(path) + "': " + decode_error;
        return EngineStatus::AssetError;
    }

    const std::uint64_t environment_id = detail::SceneStore::create_environment_id();
    if (environment_id == 0) {
        error = "the environment ID space is exhausted";
        return EngineStatus::InvalidArgument;
    }
    std::string upload_error;
    const EngineStatus upload_status = upload_environment(scene.value_, image, upload_error);
    if (upload_status != EngineStatus::Ok) {
        // The backend leaves the previous Environment attached on failure.
        error = std::move(upload_error);
        return upload_status;
    }

    data->environment = environment_id;
    environment = EnvironmentHandle{environment_id};
    return EngineStatus::Ok;
}

EngineStatus Engine::clear_scene_environment(SceneHandle scene, std::string& error) {
    error.clear();
    detail::SceneData* data = find_scene(*scenes_, scene.value_);
    if (data == nullptr) {
        error = "invalid scene handle";
        return EngineStatus::InvalidArgument;
    }
    if (data->environment != 0) {
        release_environment(scene.value_);
        data->environment = 0;
    }
    return EngineStatus::Ok;
}

EnvironmentHandle Engine::environment(SceneHandle scene) const noexcept {
    const detail::SceneData* data = find_scene(*scenes_, scene.value_);
    if (data == nullptr || data->environment == 0) {
        return EnvironmentHandle{};
    }
    return EnvironmentHandle{data->environment};
}

EngineStatus Engine::set_scene_environment_intensity(SceneHandle scene, float intensity,
                                                     std::string& error) {
    error.clear();
    detail::SceneData* data = find_scene(*scenes_, scene.value_);
    if (data == nullptr) {
        error = "invalid scene handle";
        return EngineStatus::InvalidArgument;
    }
    if (!std::isfinite(intensity) || intensity < 0.0f) {
        error = "environment intensity must be finite and non-negative";
        return EngineStatus::InvalidArgument;
    }
    data->environment_intensity = intensity;
    return EngineStatus::Ok;
}

EngineStatus Engine::set_scene_environment_rotation(SceneHandle scene, float rotation,
                                                    std::string& error) {
    error.clear();
    detail::SceneData* data = find_scene(*scenes_, scene.value_);
    if (data == nullptr) {
        error = "invalid scene handle";
        return EngineStatus::InvalidArgument;
    }
    if (!std::isfinite(rotation)) {
        error = "environment rotation must be finite";
        return EngineStatus::InvalidArgument;
    }
    data->environment_rotation = rotation;
    return EngineStatus::Ok;
}

EngineStatus Engine::load_scene(std::string_view path, SceneHandle& scene, std::string& error) {
    error.clear();
    scene = SceneHandle{};
    if (path.empty()) {
        error = "scene path is empty";
        return EngineStatus::InvalidArgument;
    }
    if (!is_initialized()) {
        error = "load_scene requires initialize";
        return EngineStatus::NotInitialized;
    }

    asset::LoadedScene loaded;
    const asset::LoadStatus status = asset::load_scene_file(path_from_utf8(path), loaded, error);
    if (status == asset::LoadStatus::IoError) {
        error = "cannot load scene '" + std::string(path) + "': " + error;
        return EngineStatus::IoError;
    }
    if (status == asset::LoadStatus::AssetError) {
        error = "cannot load scene '" + std::string(path) + "': " + error;
        return EngineStatus::AssetError;
    }

    std::uint64_t id = 0;
    if (!scenes_->create(id, error)) {
        return EngineStatus::InvalidArgument;
    }
    detail::SceneData* stored = scenes_->find(id);
    stored->data = std::move(loaded);

    std::string upload_error;
    const EngineStatus upload_status = upload_scene(id, stored->data, upload_error);
    if (upload_status != EngineStatus::Ok) {
        release_scene(id);
        scenes_->erase(id);
        error = upload_error;
        return upload_status;
    }

    Logger logger;
    for (const std::string& warning : stored->data.warnings) {
        logger.warning("scene warning: " + warning);
    }

    scene = SceneHandle{id};
    return EngineStatus::Ok;
}

EngineStatus Engine::create_node(SceneHandle scene, NodeHandle parent, NodeHandle& node,
                                 std::string& error) {
    // Copy the parent before clearing the output so callers may pass the same
    // variable as parent and output.
    const NodeHandle parent_handle = parent;
    error.clear();
    node = NodeHandle{};
    detail::SceneData* data = find_scene(*scenes_, scene.value_);
    if (data == nullptr) {
        error = "invalid scene handle";
        return EngineStatus::InvalidArgument;
    }

    std::size_t parent_index = detail::SceneStore::kInvalidIndex;
    if (parent_handle.value_ != 0) {
        if (detail::SceneStore::scene_of(parent_handle.value_) != scene.value_) {
            error = "the parent node handle belongs to a different scene";
            return EngineStatus::InvalidArgument;
        }
        parent_index = detail::SceneStore::node_of(parent_handle.value_);
        if (parent_index == detail::SceneStore::kInvalidIndex ||
            parent_index >= data->data.nodes.size()) {
            error = "the parent node handle is invalid or stale";
            return EngineStatus::InvalidArgument;
        }
    }

    if (data->data.nodes.size() >= 0xFFFFFFFEULL) {
        error = "the scene cannot hold more nodes";
        return EngineStatus::InvalidArgument;
    }
    const std::size_t index = data->data.nodes.size();
    asset::LoadedNode created;
    created.parent =
        parent_index == detail::SceneStore::kInvalidIndex ? -1 : static_cast<int>(parent_index);
    data->data.nodes.push_back(std::move(created));
    if (parent_index == detail::SceneStore::kInvalidIndex) {
        data->data.roots.push_back(static_cast<int>(index));
    } else {
        data->data.nodes[parent_index].children.push_back(static_cast<int>(index));
    }

    node = NodeHandle{detail::SceneStore::encode_node(scene.value_, index)};
    return EngineStatus::Ok;
}

EngineStatus Engine::set_node_transform(SceneHandle scene, NodeHandle node,
                                        const Transform& transform, std::string& error) {
    error.clear();
    detail::SceneData* data = find_scene(*scenes_, scene.value_);
    if (data == nullptr) {
        error = "invalid scene handle";
        return EngineStatus::InvalidArgument;
    }
    if (detail::SceneStore::scene_of(node.value_) != scene.value_) {
        error = "the node handle belongs to a different scene";
        return EngineStatus::InvalidArgument;
    }
    const std::size_t index = detail::SceneStore::node_of(node.value_);
    if (index == detail::SceneStore::kInvalidIndex || index >= data->data.nodes.size()) {
        error = "the node handle is invalid or stale";
        return EngineStatus::InvalidArgument;
    }
    data->data.nodes[index].local = transform;
    return EngineStatus::Ok;
}

EngineStatus Engine::node_world_transform(SceneHandle scene, NodeHandle node, Transform& transform,
                                          std::string& error) {
    error.clear();
    std::size_t index = 0;
    detail::SceneData* data = node_scene(*scenes_, scene.value_, node.value_, index, error);
    if (data == nullptr) {
        return EngineStatus::InvalidArgument;
    }
    transform = transform_from_matrix(node_world_matrix(*data, index));
    return EngineStatus::Ok;
}

EngineStatus Engine::set_node_world_transform(SceneHandle scene, NodeHandle node,
                                              const Transform& transform, std::string& error) {
    error.clear();
    std::size_t index = 0;
    detail::SceneData* data = node_scene(*scenes_, scene.value_, node.value_, index, error);
    if (data == nullptr) {
        return EngineStatus::InvalidArgument;
    }
    Mat4 parent_world;
    const int parent = data->data.nodes[index].parent;
    if (parent >= 0 && static_cast<std::size_t>(parent) < data->data.nodes.size()) {
        parent_world = node_world_matrix(*data, static_cast<std::size_t>(parent));
    }
    const Mat4 local = parent_world.inverse_affine() * transform.matrix();
    data->data.nodes[index].local = transform_from_matrix(local);
    return EngineStatus::Ok;
}

EngineStatus Engine::set_node_light(SceneHandle scene, NodeHandle node,
                                    const DirectionalLight& light, std::string& error) {
    error.clear();
    asset::LoadedNode* stored = node_in_scene(*scenes_, scene.value_, node.value_, error);
    if (stored == nullptr) {
        return EngineStatus::InvalidArgument;
    }
    if (!std::isfinite(light.intensity) || light.intensity < 0.0f) {
        error = "light intensity must be finite and non-negative";
        return EngineStatus::InvalidArgument;
    }
    stored->has_light = true;
    stored->light = light;
    return EngineStatus::Ok;
}

EngineStatus Engine::clear_node_light(SceneHandle scene, NodeHandle node, std::string& error) {
    error.clear();
    asset::LoadedNode* stored = node_in_scene(*scenes_, scene.value_, node.value_, error);
    if (stored == nullptr) {
        return EngineStatus::InvalidArgument;
    }
    stored->has_light = false;
    stored->light = DirectionalLight{};
    return EngineStatus::Ok;
}

std::vector<NodeHandle> Engine::lights(SceneHandle scene) const noexcept {
    std::vector<NodeHandle> result;
    const detail::SceneData* data = find_scene(*scenes_, scene.value_);
    if (data == nullptr) {
        return result;
    }
    for (std::size_t index = 0; index < data->data.nodes.size(); ++index) {
        if (data->data.nodes[index].has_light) {
            result.push_back(NodeHandle{detail::SceneStore::encode_node(scene.value_, index)});
        }
    }
    return result;
}

EngineStatus Engine::attach_mesh(SceneHandle scene, NodeHandle node, MeshHandle mesh,
                                 std::string& error) {
    error.clear();
    asset::LoadedNode* stored = node_in_scene(*scenes_, scene.value_, node.value_, error);
    if (stored == nullptr) {
        return EngineStatus::InvalidArgument;
    }
    if (!mesh_belongs_to(*scenes_, scene.value_, mesh.value_)) {
        error = "the mesh handle is invalid, stale, or belongs to a different scene";
        return EngineStatus::InvalidArgument;
    }
    stored->mesh = static_cast<int>(detail::SceneStore::mesh_of(mesh.value_));
    return EngineStatus::Ok;
}

std::vector<MeshHandle> Engine::meshes(SceneHandle scene) const noexcept {
    std::vector<MeshHandle> result;
    const detail::SceneData* data = find_scene(*scenes_, scene.value_);
    if (data == nullptr) {
        return result;
    }
    result.reserve(data->data.meshes.size());
    for (std::size_t index = 0; index < data->data.meshes.size(); ++index) {
        result.push_back(MeshHandle{detail::SceneStore::encode_mesh(scene.value_, index)});
    }
    return result;
}

NodeHandle Engine::active_camera(SceneHandle scene) const noexcept {
    const detail::SceneData* data = find_scene(*scenes_, scene.value_);
    if (data == nullptr || data->data.active_camera < 0 ||
        static_cast<std::size_t>(data->data.active_camera) >= data->data.nodes.size()) {
        return NodeHandle{};
    }
    return NodeHandle{detail::SceneStore::encode_node(
        scene.value_, static_cast<std::size_t>(data->data.active_camera))};
}

const GpuTiming& Engine::gpu_timing() const noexcept {
    // Backends without timestamp queries report an unavailable snapshot.
    static const GpuTiming unavailable;
    return unavailable;
}

EngineStatus Engine::render_scene(SceneHandle scene, std::string& error) {
    error.clear();
    if (!is_initialized()) {
        error = "render_scene requires initialize";
        return EngineStatus::NotInitialized;
    }
    const detail::SceneData* data = find_scene(*scenes_, scene.value_);
    if (data == nullptr) {
        error = "invalid scene handle";
        return EngineStatus::InvalidArgument;
    }
    const detail::SceneRenderSettings settings{
        .exposure = data->exposure,
        .environment_intensity = data->environment_intensity,
        .environment_rotation = data->environment_rotation,
        .bloom_intensity = data->bloom_intensity,
    };
    return render_scene_data(scene.value_, data->data, settings, error);
}

bool Engine::is_initialized() const noexcept {
    return false;
}

EngineStatus Engine::upload_scene(std::uint64_t, const asset::LoadedScene&, std::string&) {
    return EngineStatus::Ok;
}

EngineStatus Engine::upload_environment(std::uint64_t, const asset::FloatImage&,
                                        std::string& error) {
    error = "this engine backend cannot load environments";
    return EngineStatus::UnsupportedPlatform;
}

void Engine::release_environment(std::uint64_t) noexcept {}

void Engine::release_scene(std::uint64_t) noexcept {}

EngineStatus Engine::render_scene_data(std::uint64_t, const asset::LoadedScene&,
                                       const detail::SceneRenderSettings&, std::string& error) {
    error = "this engine backend cannot render scenes";
    return EngineStatus::UnsupportedPlatform;
}

void Engine::shutdown_impl() noexcept {}

void Engine::release_all_scenes() noexcept {
    const std::vector<std::uint64_t> ids = scenes_->ids();
    for (std::uint64_t id : ids) {
        release_scene(id);
    }
    scenes_->clear();
}

std::unique_ptr<Engine> Engine::create(std::string& error) {
    error.clear();
#if defined(_WIN32) || defined(__linux__)
    return detail::create_vulkan_engine();
#else
    error = "no engine backend is available on this platform yet";
    return nullptr;
#endif
}

}  // namespace aurora
