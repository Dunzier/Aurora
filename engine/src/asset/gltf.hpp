#pragma once

#include <aurora/math.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace aurora::asset {

// glTF componentType values used by the M2 subset.
constexpr int kComponentByte = 5120;
constexpr int kComponentUnsignedByte = 5121;
constexpr int kComponentShort = 5122;
constexpr int kComponentUnsignedShort = 5123;
constexpr int kComponentUnsignedInt = 5125;
constexpr int kComponentFloat = 5126;

struct BufferViewData {
    std::size_t buffer = 0;
    std::size_t byte_offset = 0;
    std::size_t byte_length = 0;
    std::size_t byte_stride = 0;  // 0 means tightly packed
};

struct SparseIndicesData {
    std::size_t buffer_view = 0;
    std::size_t byte_offset = 0;
    int component_type = kComponentUnsignedShort;
};

struct SparseValuesData {
    std::size_t buffer_view = 0;
    std::size_t byte_offset = 0;
};

struct SparseData {
    std::size_t count = 0;
    SparseIndicesData indices;
    SparseValuesData values;
};

struct AccessorData {
    int component_type = 0;
    std::string type;
    std::size_t count = 0;
    std::size_t byte_offset = 0;
    bool has_buffer_view = false;
    std::size_t buffer_view = 0;
    bool normalized = false;
    bool has_min = false;
    bool has_max = false;
    std::vector<double> min;
    std::vector<double> max;
    bool has_sparse = false;
    SparseData sparse;

    // Derived during validation.
    std::size_t components = 0;
    std::size_t element_size = 0;
};

struct ImageData {
    bool from_buffer_view = false;
    std::size_t buffer_view = 0;
    std::string uri;
    std::string mime_type;
    std::string name;
};

enum class SamplerWrap {
    Repeat,
    ClampToEdge,
    MirroredRepeat,
};

enum class SamplerMagFilter {
    Nearest,
    Linear,
};

enum class SamplerMinFilter {
    Nearest,
    Linear,
    NearestMipmapNearest,
    LinearMipmapNearest,
    NearestMipmapLinear,
    LinearMipmapLinear,
};

struct SamplerData {
    SamplerWrap wrap_s = SamplerWrap::Repeat;
    SamplerWrap wrap_t = SamplerWrap::Repeat;
    SamplerMagFilter mag_filter = SamplerMagFilter::Linear;
    SamplerMinFilter min_filter = SamplerMinFilter::LinearMipmapLinear;
    std::string name;
};

struct TextureData {
    bool has_source = false;
    std::size_t source = 0;
    bool has_sampler = false;
    std::size_t sampler = 0;
    std::string name;
};

struct TextureReference {
    std::size_t index = 0;
    int tex_coord = 0;
};

struct MaterialData {
    std::array<double, 4> base_color_factor{1.0, 1.0, 1.0, 1.0};
    bool has_base_color_texture = false;
    TextureReference base_color_texture;
    double metallic_factor = 1.0;
    double roughness_factor = 1.0;
    bool has_metallic_roughness_texture = false;
    TextureReference metallic_roughness_texture;
    bool has_normal_texture = false;
    TextureReference normal_texture;
    double normal_scale = 1.0;
    bool has_occlusion_texture = false;
    TextureReference occlusion_texture;
    double occlusion_strength = 1.0;
    std::array<double, 3> emissive_factor{0.0, 0.0, 0.0};
    bool has_emissive_texture = false;
    TextureReference emissive_texture;
    std::string alpha_mode = "OPAQUE";
    double alpha_cutoff = 0.5;
    bool double_sided = false;
    std::string name;
};

struct PrimitiveData {
    int mode = 4;
    std::vector<std::pair<std::string, std::size_t>> attributes;
    bool has_indices = false;
    std::size_t indices = 0;
    bool has_material = false;
    std::size_t material = 0;
    bool has_targets = false;
};

struct MeshData {
    std::string name;
    std::vector<PrimitiveData> primitives;
};

struct NodeData {
    std::string name;
    Transform local;
    int parent = -1;
    std::vector<std::size_t> children;
    bool has_mesh = false;
    std::size_t mesh = 0;
    bool has_camera = false;
    std::size_t camera = 0;
};

struct GltfScene {
    std::string name;
    std::vector<std::size_t> nodes;
};

struct CameraData {
    enum class Type {
        Perspective,
        Orthographic,
    };
    Type type = Type::Perspective;
    double yfov = 0.0;
    double znear = 0.0;
    double zfar = 0.0;
    bool has_zfar = false;
    double aspect_ratio = 0.0;
    bool has_aspect_ratio = false;
    double xmag = 0.0;
    double ymag = 0.0;
    std::string name;
};

// A parsed and structurally validated glTF 2.0 asset. Buffers are resolved
// (GLB BIN, data URIs, sidecar files); images are kept as references so a
// missing or undecodable texture can degrade locally in the loader.
struct GltfAsset {
    std::string version;
    std::vector<std::vector<std::uint8_t>> buffers;
    std::vector<BufferViewData> buffer_views;
    std::vector<AccessorData> accessors;
    std::vector<ImageData> images;
    std::vector<SamplerData> samplers;
    std::vector<TextureData> textures;
    std::vector<MaterialData> materials;
    std::vector<MeshData> meshes;
    std::vector<NodeData> nodes;
    std::vector<GltfScene> scenes;
    std::vector<CameraData> cameras;
    std::optional<std::size_t> default_scene;
    std::vector<std::string> warnings;
    std::size_t animation_count = 0;
    std::size_t skin_count = 0;
    std::filesystem::path base_directory;
};

// The chunks of a GLB container. The spans point into the input bytes.
struct GlbContents {
    std::span<const std::uint8_t> json;
    std::span<const std::uint8_t> binary;
};

// Validates the 12-byte GLB header and chunk layout. Unknown chunks after the
// JSON and BIN chunks are ignored; a missing or misordered JSON chunk and a
// second BIN chunk are rejected.
[[nodiscard]] bool read_glb(std::span<const std::uint8_t> bytes, GlbContents& contents,
                            std::string& error);

// Reads, parses, and validates a .gltf or .glb asset. Returns false and fills
// `error` on failure; `io_error` distinguishes a filesystem read failure from a
// malformed or unsupported asset.
[[nodiscard]] bool parse_gltf_file(const std::filesystem::path& path, GltfAsset& asset,
                                   std::string& error, bool& io_error);

// Parses an asset already in memory. Relative sidecar resources resolve
// against `base_directory`.
[[nodiscard]] bool parse_gltf_bytes(std::span<const std::uint8_t> bytes,
                                    const std::filesystem::path& base_directory, GltfAsset& asset,
                                    std::string& error, bool& io_error);

// Reads every component of an accessor as a float, in element order. Sparse
// substitution is applied. The caller knows the component count from the
// accessor.
[[nodiscard]] bool read_accessor_floats(const GltfAsset& asset, std::size_t accessor,
                                        std::vector<float>& values, std::string& error);

// Reads a SCALAR unsigned-integer accessor. Sparse substitution is applied.
[[nodiscard]] bool read_accessor_indices(const GltfAsset& asset, std::size_t accessor,
                                         std::vector<std::uint32_t>& values, std::string& error);

// Loads the encoded bytes for an image. The declared MIME type is returned so
// the decoder can verify it matches the bytes. Failures are per-image and are
// reported to the caller instead of failing the whole asset.
[[nodiscard]] bool load_image_bytes(const GltfAsset& asset, std::size_t image,
                                    std::vector<std::uint8_t>& bytes, std::string& mime_type,
                                    std::string& error);

}  // namespace aurora::asset
