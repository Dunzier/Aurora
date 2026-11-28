#pragma once

#include <aurora/math.hpp>
#include <aurora/scene.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "image.hpp"

namespace aurora::asset {

enum class LoadStatus {
    Ok,
    IoError,
    AssetError,
};

enum class WrapMode {
    Repeat,
    ClampToEdge,
    MirroredRepeat,
};

enum class FilterMode {
    Nearest,
    Linear,
};

enum class MipmapMode {
    None,
    Nearest,
    Linear,
};

struct SamplerState {
    WrapMode wrap_s = WrapMode::Repeat;
    WrapMode wrap_t = WrapMode::Repeat;
    FilterMode mag_filter = FilterMode::Linear;
    FilterMode min_filter = FilterMode::Linear;
    MipmapMode mipmap = MipmapMode::Linear;
};

enum class AlphaMode {
    Opaque,
    Mask,
};

struct LoadedVertex {
    Vec3 position{};
    Vec3 normal{};   // imported normal; zero when absent
    Vec4 tangent{};  // xyz direction with handedness in w; zero when absent
    Vec2 uv{};       // TEXCOORD_0
    Vec2 uv1{};      // TEXCOORD_1
    Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
};

struct LoadedPrimitive {
    std::vector<LoadedVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::size_t material = 0;
};

struct LoadedMesh {
    std::string name;
    std::vector<LoadedPrimitive> primitives;
};

struct LoadedTexture {
    std::string name;
    Image image;
    SamplerState sampler;
};

enum class TextureColorSpace {
    Srgb,
    Linear,
};

struct LoadedTextureRef {
    bool has_texture = false;
    std::size_t texture = 0;
    int tex_coord = 0;
    TextureColorSpace color_space = TextureColorSpace::Linear;
};

// The glTF core metallic-roughness material. Factors default to the glTF
// defaults; each texture keeps the colour space its channel expects.
struct LoadedMaterial {
    std::string name;
    Vec4 base_color{1.0f, 1.0f, 1.0f, 1.0f};
    LoadedTextureRef base_color_texture;
    float metallic = 1.0f;
    float roughness = 1.0f;
    LoadedTextureRef metallic_roughness_texture;
    LoadedTextureRef normal_texture;
    float normal_scale = 1.0f;
    LoadedTextureRef occlusion_texture;
    float occlusion_strength = 1.0f;
    Vec3 emissive{0.0f, 0.0f, 0.0f};
    LoadedTextureRef emissive_texture;
    AlphaMode alpha_mode = AlphaMode::Opaque;
    float alpha_cutoff = 0.5f;
    bool double_sided = false;
};

struct LoadedCamera {
    bool orthographic = false;
    float yfov = 0.0f;
    float znear = 0.0f;
    float zfar = 0.0f;
    bool has_zfar = false;
    float aspect_ratio = 0.0f;
    bool has_aspect_ratio = false;
    float xmag = 0.0f;
    float ymag = 0.0f;
};

struct LoadedNode {
    std::string name;
    Transform local;
    int parent = -1;
    std::vector<int> children;
    int mesh = -1;
    bool has_camera = false;
    LoadedCamera camera;
    bool has_light = false;
    DirectionalLight light;
};

// The engine-facing result of importing a glTF asset. Meshes are CPU-side
// vertex and index streams, textures are decoded RGBA images, and the node
// hierarchy is the default scene with a camera guaranteed to be active.
struct LoadedScene {
    std::vector<LoadedNode> nodes;
    std::vector<LoadedMesh> meshes;
    std::vector<LoadedMaterial> materials;
    std::vector<LoadedTexture> textures;
    std::vector<int> roots;
    int active_camera = -1;
    std::vector<std::string> warnings;
};

// The world-space bounding sphere of every node that carries a mesh. An
// empty scene keeps the default radius so cameras and light fits stay finite.
struct SceneSphere {
    Vec3 center{};
    float radius = 1.0F;
};

[[nodiscard]] SceneSphere scene_sphere(const LoadedScene& scene);

// Same, reusing world matrices already computed for the nodes. `world` must be
// indexed like LoadedScene::nodes; otherwise the default sphere is returned.
[[nodiscard]] SceneSphere scene_sphere(const LoadedScene& scene, std::span<const Mat4> world);

// Loads a .gltf or .glb file and adapts it to the engine's scene model.
// Structural problems and filesystem failures are distinguished by the
// returned status; a texture that cannot be decoded drops the channel that
// references it and appears in LoadedScene::warnings.
[[nodiscard]] LoadStatus load_scene_file(const std::filesystem::path& path, LoadedScene& scene,
                                         std::string& error);

// Loads an asset already in memory. Relative resources resolve against
// `base_directory`.
[[nodiscard]] LoadStatus load_scene_bytes(std::span<const std::uint8_t> bytes,
                                          const std::filesystem::path& base_directory,
                                          LoadedScene& scene, std::string& error);

// World-space matrices for every node, indexed like LoadedScene::nodes.
// Children compose as parent_world * local. The node hierarchy is validated,
// so this terminates even for deeply nested assets.
[[nodiscard]] std::vector<Mat4> world_transforms(const LoadedScene& scene);

}  // namespace aurora::asset
