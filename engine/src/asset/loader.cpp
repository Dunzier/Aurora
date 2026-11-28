#include "loader.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>

#include "gltf.hpp"
#include "quaternion.hpp"

namespace aurora::asset {
namespace {

constexpr int kTriangles = 4;

std::size_t max_component_value(int component_type) {
    switch (component_type) {
        case kComponentUnsignedByte:
            return 255;
        case kComponentUnsignedShort:
            return 65535;
        case kComponentUnsignedInt:
            return std::numeric_limits<std::uint32_t>::max();
        default:
            return 0;
    }
}

WrapMode wrap_mode(SamplerWrap wrap) {
    switch (wrap) {
        case SamplerWrap::ClampToEdge:
            return WrapMode::ClampToEdge;
        case SamplerWrap::MirroredRepeat:
            return WrapMode::MirroredRepeat;
        case SamplerWrap::Repeat:
        default:
            return WrapMode::Repeat;
    }
}

SamplerState sampler_state(const GltfAsset& asset, const TextureData& texture) {
    SamplerData data;
    if (texture.has_sampler) {
        data = asset.samplers[texture.sampler];
    }
    SamplerState state;
    state.wrap_s = wrap_mode(data.wrap_s);
    state.wrap_t = wrap_mode(data.wrap_t);
    state.mag_filter =
        data.mag_filter == SamplerMagFilter::Nearest ? FilterMode::Nearest : FilterMode::Linear;
    switch (data.min_filter) {
        case SamplerMinFilter::Nearest:
            state.min_filter = FilterMode::Nearest;
            state.mipmap = MipmapMode::None;
            break;
        case SamplerMinFilter::Linear:
            state.min_filter = FilterMode::Linear;
            state.mipmap = MipmapMode::None;
            break;
        case SamplerMinFilter::NearestMipmapNearest:
            state.min_filter = FilterMode::Nearest;
            state.mipmap = MipmapMode::Nearest;
            break;
        case SamplerMinFilter::LinearMipmapNearest:
            state.min_filter = FilterMode::Linear;
            state.mipmap = MipmapMode::Nearest;
            break;
        case SamplerMinFilter::NearestMipmapLinear:
            state.min_filter = FilterMode::Nearest;
            state.mipmap = MipmapMode::Linear;
            break;
        case SamplerMinFilter::LinearMipmapLinear:
            state.min_filter = FilterMode::Linear;
            state.mipmap = MipmapMode::Linear;
            break;
    }
    return state;
}

const std::size_t* find_attribute(const PrimitiveData& primitive, std::string_view name) {
    for (const auto& [attribute_name, accessor] : primitive.attributes) {
        if (attribute_name == name) {
            return &accessor;
        }
    }
    return nullptr;
}

// The rotation whose local -Z is `forward` and whose local +Y is as close to
// `up_hint` as the two allow.
Quat orientation_from_forward(const Vec3& forward, const Vec3& up_hint) {
    const Vec3 back = forward * -1.0f;
    Vec3 reference_up = up_hint;
    Vec3 right = cross(reference_up, back);
    if (right.length() < 1e-5f) {
        reference_up = {1.0f, 0.0f, 0.0f};
        right = cross(reference_up, back);
    }
    right = right.normalized();
    const Vec3 up = cross(back, right).normalized();
    return quaternion_from_columns(right, up, back);
}

void append_root(LoadedScene& scene, LoadedNode node) {
    scene.nodes.push_back(std::move(node));
    scene.roots.push_back(static_cast<int>(scene.nodes.size() - 1));
}

const char* uv_attribute_name(int tex_coord) {
    return tex_coord == 1 ? "TEXCOORD_1" : "TEXCOORD_0";
}

class Loader {
public:
    Loader(const GltfAsset& asset, LoadedScene& scene, std::string& error)
        : asset_(asset), scene_(scene), error_(error) {
        texture_slots_.resize(asset.textures.size());
    }

    [[nodiscard]] bool run();

private:
    [[nodiscard]] bool build_materials();
    [[nodiscard]] bool build_meshes();
    [[nodiscard]] bool build_hierarchy();
    [[nodiscard]] bool build_primitive(const PrimitiveData& primitive, LoadedPrimitive& output);
    [[nodiscard]] std::optional<std::size_t> resolve_texture(std::size_t texture);
    [[nodiscard]] std::size_t default_material();
    [[nodiscard]] bool read_positions(std::size_t accessor, std::vector<Vec3>& positions);
    [[nodiscard]] bool read_float_attribute(const std::size_t* accessor, std::size_t count,
                                            std::size_t components, const char* name,
                                            std::vector<float>& values);
    [[nodiscard]] bool read_normals(const std::size_t* accessor, std::size_t count,
                                    std::vector<Vec3>& normals);
    [[nodiscard]] bool read_tangents(const std::size_t* accessor, std::size_t count,
                                     std::vector<Vec4>& tangents);
    [[nodiscard]] bool read_uvs(const std::size_t* accessor, std::size_t count,
                                std::vector<Vec2>& uvs);
    [[nodiscard]] bool read_colors(const std::size_t* accessor, std::size_t count,
                                   std::vector<Vec4>& colors);
    [[nodiscard]] bool read_indices(const PrimitiveData& primitive, std::size_t vertex_count,
                                    std::vector<std::uint32_t>& indices);
    void synthesize_camera();
    void synthesize_key_light();

    [[nodiscard]] bool fail(const std::string& message) {
        error_ = message;
        return false;
    }

    void warn(const std::string& message) {
        scene_.warnings.push_back(message);
    }

    struct TextureSlot {
        bool attempted = false;
        std::optional<std::size_t> texture;
    };

    const GltfAsset& asset_;
    LoadedScene& scene_;
    std::string& error_;
    std::vector<TextureSlot> texture_slots_;
    std::optional<std::size_t> default_material_;
};

bool Loader::run() {
    if (!build_materials()) {
        return false;
    }
    if (!build_meshes()) {
        return false;
    }
    return build_hierarchy();
}

std::size_t Loader::default_material() {
    if (!default_material_.has_value()) {
        LoadedMaterial material;
        material.name = "default material";
        scene_.materials.push_back(material);
        default_material_ = scene_.materials.size() - 1;
    }
    return *default_material_;
}

std::optional<std::size_t> Loader::resolve_texture(std::size_t texture) {
    if (texture >= asset_.textures.size()) {
        return std::nullopt;
    }
    TextureSlot& slot = texture_slots_[texture];
    if (slot.attempted) {
        return slot.texture;
    }
    slot.attempted = true;
    const TextureData& source = asset_.textures[texture];
    if (!source.has_source) {
        slot.texture = std::nullopt;
        warn("texture " + std::to_string(texture) +
             " has no image source; the channel that references it is ignored");
        return std::nullopt;
    }
    std::vector<std::uint8_t> bytes;
    std::string mime_type;
    std::string decode_error;
    if (!load_image_bytes(asset_, source.source, bytes, mime_type, decode_error)) {
        slot.texture = std::nullopt;
        warn("texture " + std::to_string(texture) + " could not be loaded: " + decode_error +
             "; the channel that references it is ignored");
        return std::nullopt;
    }
    Image image;
    if (!decode_image(bytes, mime_type, image, decode_error)) {
        slot.texture = std::nullopt;
        warn("texture " + std::to_string(texture) + " could not be decoded: " + decode_error +
             "; the channel that references it is ignored");
        return std::nullopt;
    }
    LoadedTexture loaded;
    loaded.image = std::move(image);
    loaded.sampler = sampler_state(asset_, source);
    loaded.name = source.name.empty() ? asset_.images[source.source].name : source.name;
    scene_.textures.push_back(std::move(loaded));
    slot.texture = scene_.textures.size() - 1;
    return slot.texture;
}

bool Loader::build_materials() {
    for (std::size_t index = 0; index < asset_.materials.size(); ++index) {
        const MaterialData& source = asset_.materials[index];
        LoadedMaterial material;
        material.name = source.name.empty() ? "material " + std::to_string(index) : source.name;
        material.base_color = {static_cast<float>(source.base_color_factor[0]),
                               static_cast<float>(source.base_color_factor[1]),
                               static_cast<float>(source.base_color_factor[2]),
                               static_cast<float>(source.base_color_factor[3])};
        material.metallic = static_cast<float>(source.metallic_factor);
        material.roughness = static_cast<float>(source.roughness_factor);
        material.normal_scale = static_cast<float>(source.normal_scale);
        material.occlusion_strength = static_cast<float>(source.occlusion_strength);
        material.emissive = {static_cast<float>(source.emissive_factor[0]),
                             static_cast<float>(source.emissive_factor[1]),
                             static_cast<float>(source.emissive_factor[2])};
        material.double_sided = source.double_sided;
        if (source.alpha_mode == "MASK") {
            material.alpha_mode = AlphaMode::Mask;
            material.alpha_cutoff = static_cast<float>(source.alpha_cutoff);
        } else {
            material.alpha_mode = AlphaMode::Opaque;
            if (source.alpha_mode == "BLEND") {
                warn("material " + std::to_string(index) +
                     " uses BLEND alpha, which is not supported; it is rendered as OPAQUE");
            }
        }

        const auto resolve = [&](LoadedTextureRef& slot, const TextureReference& reference,
                                 bool present, TextureColorSpace color_space) {
            slot.color_space = color_space;
            slot.tex_coord = reference.tex_coord;
            if (!present) {
                return;
            }
            const std::optional<std::size_t> texture = resolve_texture(reference.index);
            if (texture.has_value()) {
                slot.has_texture = true;
                slot.texture = *texture;
            }
        };
        resolve(material.base_color_texture, source.base_color_texture,
                source.has_base_color_texture, TextureColorSpace::Srgb);
        resolve(material.metallic_roughness_texture, source.metallic_roughness_texture,
                source.has_metallic_roughness_texture, TextureColorSpace::Linear);
        resolve(material.normal_texture, source.normal_texture, source.has_normal_texture,
                TextureColorSpace::Linear);
        resolve(material.occlusion_texture, source.occlusion_texture, source.has_occlusion_texture,
                TextureColorSpace::Linear);
        resolve(material.emissive_texture, source.emissive_texture, source.has_emissive_texture,
                TextureColorSpace::Srgb);
        scene_.materials.push_back(std::move(material));
    }
    return true;
}

bool Loader::read_positions(std::size_t accessor, std::vector<Vec3>& positions) {
    std::vector<float> values;
    std::string error;
    if (!read_accessor_floats(asset_, accessor, values, error)) {
        return fail("cannot read POSITION data: " + error);
    }
    const AccessorData& data = asset_.accessors[accessor];
    positions.resize(data.count);
    Vec3 minimum{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                 std::numeric_limits<float>::max()};
    Vec3 maximum{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(),
                 std::numeric_limits<float>::lowest()};
    for (std::size_t index = 0; index < data.count; ++index) {
        const float x = values[index * 3];
        const float y = values[index * 3 + 1];
        const float z = values[index * 3 + 2];
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
            return fail("POSITION data contains a non-finite value");
        }
        positions[index] = {x, y, z};
        minimum.x = std::min(minimum.x, x);
        minimum.y = std::min(minimum.y, y);
        minimum.z = std::min(minimum.z, z);
        maximum.x = std::max(maximum.x, x);
        maximum.y = std::max(maximum.y, y);
        maximum.z = std::max(maximum.z, z);
    }
    if (!data.has_min || !data.has_max) {
        return fail("POSITION accessor is missing min or max");
    }
    const auto matches = [](float actual, double declared) {
        return std::abs(static_cast<double>(actual) - declared) <=
               1e-4 * std::max(1.0, std::abs(declared));
    };
    if (!matches(minimum.x, data.min[0]) || !matches(minimum.y, data.min[1]) ||
        !matches(minimum.z, data.min[2]) || !matches(maximum.x, data.max[0]) ||
        !matches(maximum.y, data.max[1]) || !matches(maximum.z, data.max[2])) {
        return fail("POSITION accessor min/max does not match its data");
    }
    return true;
}

bool Loader::read_float_attribute(const std::size_t* accessor, std::size_t count,
                                  std::size_t components, const char* name,
                                  std::vector<float>& values) {
    values.clear();
    if (accessor == nullptr) {
        return true;
    }
    const AccessorData& data = asset_.accessors[*accessor];
    const char* type = components == 3 ? "VEC3" : "VEC4";
    if (data.type != type || data.component_type != kComponentFloat) {
        return fail(std::string(name) + " must be a " + type + " float accessor");
    }
    if (data.count != count) {
        return fail(std::string("a ") + name + " accessor count does not match POSITION");
    }
    std::string error;
    if (!read_accessor_floats(asset_, *accessor, values, error)) {
        return fail(std::string("cannot read ") + name + " data: " + error);
    }
    for (float value : values) {
        if (!std::isfinite(value)) {
            return fail(std::string(name) + " data contains a non-finite value");
        }
    }
    return true;
}

bool Loader::read_normals(const std::size_t* accessor, std::size_t count,
                          std::vector<Vec3>& normals) {
    normals.assign(count, Vec3{0.0f, 0.0f, 0.0f});
    std::vector<float> values;
    if (!read_float_attribute(accessor, count, 3, "NORMAL", values)) {
        return false;
    }
    if (accessor == nullptr) {
        return true;
    }
    for (std::size_t index = 0; index < count; ++index) {
        normals[index] = {values[index * 3], values[index * 3 + 1], values[index * 3 + 2]};
    }
    return true;
}

bool Loader::read_tangents(const std::size_t* accessor, std::size_t count,
                           std::vector<Vec4>& tangents) {
    tangents.assign(count, Vec4{0.0f, 0.0f, 0.0f, 0.0f});
    std::vector<float> values;
    if (!read_float_attribute(accessor, count, 4, "TANGENT", values)) {
        return false;
    }
    if (accessor == nullptr) {
        return true;
    }
    for (std::size_t index = 0; index < count; ++index) {
        tangents[index] = {values[index * 4], values[index * 4 + 1], values[index * 4 + 2],
                           values[index * 4 + 3]};
    }
    return true;
}

bool Loader::read_uvs(const std::size_t* accessor, std::size_t count, std::vector<Vec2>& uvs) {
    uvs.assign(count, Vec2{0.0f, 0.0f});
    if (accessor == nullptr) {
        return true;
    }
    const AccessorData& data = asset_.accessors[*accessor];
    if (data.type != "VEC2" ||
        (data.component_type != kComponentFloat && data.component_type != kComponentUnsignedByte &&
         data.component_type != kComponentUnsignedShort)) {
        warn("a TEXCOORD attribute has an unsupported type or component and was ignored");
        return true;
    }
    if (data.count != count) {
        return fail("a TEXCOORD accessor count does not match POSITION");
    }
    std::vector<float> values;
    std::string error;
    if (!read_accessor_floats(asset_, *accessor, values, error)) {
        return fail("cannot read TEXCOORD data: " + error);
    }
    for (std::size_t index = 0; index < count; ++index) {
        uvs[index] = {values[index * 2], values[index * 2 + 1]};
    }
    return true;
}

bool Loader::read_colors(const std::size_t* accessor, std::size_t count,
                         std::vector<Vec4>& colors) {
    colors.assign(count, Vec4{1.0f, 1.0f, 1.0f, 1.0f});
    if (accessor == nullptr) {
        return true;
    }
    const AccessorData& data = asset_.accessors[*accessor];
    if ((data.type != "VEC3" && data.type != "VEC4") ||
        (data.component_type != kComponentFloat && data.component_type != kComponentUnsignedByte &&
         data.component_type != kComponentUnsignedShort)) {
        warn("COLOR_0 has an unsupported type or component and was ignored");
        return true;
    }
    if (data.count != count) {
        return fail("a COLOR_0 accessor count does not match POSITION");
    }
    std::vector<float> values;
    std::string error;
    if (!read_accessor_floats(asset_, *accessor, values, error)) {
        return fail("cannot read COLOR_0 data: " + error);
    }
    const std::size_t components = data.components;
    float scale = 1.0f;
    if (!data.normalized && data.component_type == kComponentUnsignedByte) {
        scale = 1.0f / 255.0f;
    } else if (!data.normalized && data.component_type == kComponentUnsignedShort) {
        scale = 1.0f / 65535.0f;
    }
    for (std::size_t index = 0; index < count; ++index) {
        const float red = std::clamp(values[index * components] * scale, 0.0f, 1.0f);
        const float green = std::clamp(values[index * components + 1] * scale, 0.0f, 1.0f);
        const float blue = std::clamp(values[index * components + 2] * scale, 0.0f, 1.0f);
        const float alpha =
            components == 4 ? std::clamp(values[index * components + 3] * scale, 0.0f, 1.0f) : 1.0f;
        colors[index] = {red, green, blue, alpha};
    }
    return true;
}

bool Loader::read_indices(const PrimitiveData& primitive, std::size_t vertex_count,
                          std::vector<std::uint32_t>& indices) {
    if (!primitive.has_indices) {
        indices.resize(vertex_count);
        for (std::size_t index = 0; index < vertex_count; ++index) {
            indices[index] = static_cast<std::uint32_t>(index);
        }
        return true;
    }
    std::string error;
    if (!read_accessor_indices(asset_, primitive.indices, indices, error)) {
        return fail("cannot read primitive indices: " + error);
    }
    if (indices.size() % 3 != 0) {
        return fail("a TRIANGLES primitive has an index count that is not a multiple of 3");
    }
    const std::size_t forbidden =
        max_component_value(asset_.accessors[primitive.indices].component_type);
    for (std::uint32_t index : indices) {
        if (index >= vertex_count) {
            return fail("a primitive index is outside its vertex range");
        }
        if (static_cast<std::size_t>(index) == forbidden) {
            return fail("a primitive index uses the reserved primitive-restart value");
        }
    }
    return true;
}

bool Loader::build_primitive(const PrimitiveData& primitive, LoadedPrimitive& output) {
    if (primitive.mode != kTriangles) {
        return true;
    }
    const std::size_t* position_accessor = find_attribute(primitive, "POSITION");
    if (position_accessor == nullptr) {
        return fail("a primitive has no POSITION attribute");
    }
    std::vector<Vec3> positions;
    if (!read_positions(*position_accessor, positions)) {
        return false;
    }
    const std::size_t vertex_count = positions.size();

    std::size_t material_index = 0;
    if (primitive.has_material) {
        if (primitive.material >= scene_.materials.size()) {
            return fail("a primitive refers to a missing material");
        }
        material_index = primitive.material;
    } else {
        material_index = default_material();
    }

    // A texture whose UV set this primitive lacks is dropped for this
    // primitive only, so a shared material keeps its channels for primitives
    // that do define the attribute.
    const auto uv_missing = [&](const LoadedTextureRef& slot) {
        if (!slot.has_texture) {
            return false;
        }
        return find_attribute(primitive, uv_attribute_name(slot.tex_coord)) == nullptr;
    };
    const LoadedMaterial& material = scene_.materials[material_index];
    if (uv_missing(material.base_color_texture) ||
        uv_missing(material.metallic_roughness_texture) || uv_missing(material.normal_texture) ||
        uv_missing(material.occlusion_texture) || uv_missing(material.emissive_texture)) {
        LoadedMaterial clone = material;
        const auto drop = [&](LoadedTextureRef& slot, const char* channel) {
            if (!uv_missing(slot)) {
                return;
            }
            slot.has_texture = false;
            warn(std::string("a material uses ") + uv_attribute_name(slot.tex_coord) +
                 " but its primitive does not define it; the " + channel + " texture is ignored");
        };
        drop(clone.base_color_texture, "base-colour");
        drop(clone.metallic_roughness_texture, "metallic-roughness");
        drop(clone.normal_texture, "normal");
        drop(clone.occlusion_texture, "occlusion");
        drop(clone.emissive_texture, "emissive");
        scene_.materials.push_back(std::move(clone));
        material_index = scene_.materials.size() - 1;
    }

    std::vector<Vec3> normals;
    if (!read_normals(find_attribute(primitive, "NORMAL"), vertex_count, normals)) {
        return false;
    }
    std::vector<Vec4> tangents;
    if (!read_tangents(find_attribute(primitive, "TANGENT"), vertex_count, tangents)) {
        return false;
    }
    std::vector<Vec2> uvs;
    if (!read_uvs(find_attribute(primitive, "TEXCOORD_0"), vertex_count, uvs)) {
        return false;
    }
    std::vector<Vec2> uvs1;
    if (!read_uvs(find_attribute(primitive, "TEXCOORD_1"), vertex_count, uvs1)) {
        return false;
    }
    std::vector<Vec4> colors;
    if (!read_colors(find_attribute(primitive, "COLOR_0"), vertex_count, colors)) {
        return false;
    }

    output.vertices.resize(vertex_count);
    for (std::size_t index = 0; index < vertex_count; ++index) {
        LoadedVertex& vertex = output.vertices[index];
        vertex.position = positions[index];
        vertex.normal = normals[index];
        vertex.tangent = tangents[index];
        vertex.uv = uvs[index];
        vertex.uv1 = uvs1[index];
        vertex.color = colors[index];
    }
    if (!read_indices(primitive, vertex_count, output.indices)) {
        return false;
    }
    output.material = material_index;
    return true;
}

bool Loader::build_meshes() {
    scene_.meshes.resize(asset_.meshes.size());
    for (std::size_t mesh_index = 0; mesh_index < asset_.meshes.size(); ++mesh_index) {
        const MeshData& source = asset_.meshes[mesh_index];
        LoadedMesh& mesh = scene_.meshes[mesh_index];
        mesh.name = source.name.empty() ? "mesh " + std::to_string(mesh_index) : source.name;
        for (const PrimitiveData& primitive : source.primitives) {
            LoadedPrimitive loaded;
            if (!build_primitive(primitive, loaded)) {
                return false;
            }
            if (primitive.mode == kTriangles) {
                mesh.primitives.push_back(std::move(loaded));
            }
        }
    }
    return true;
}

bool Loader::build_hierarchy() {
    if (!asset_.default_scene.has_value()) {
        return fail("the asset has no default scene");
    }
    const GltfScene& scene = asset_.scenes[*asset_.default_scene];

    std::vector<bool> reachable(asset_.nodes.size(), false);
    std::vector<std::size_t> stack(scene.nodes.rbegin(), scene.nodes.rend());
    while (!stack.empty()) {
        const std::size_t node = stack.back();
        stack.pop_back();
        if (reachable[node]) {
            continue;
        }
        reachable[node] = true;
        for (std::size_t child : asset_.nodes[node].children) {
            stack.push_back(child);
        }
    }

    std::vector<int> mapping(asset_.nodes.size(), -1);
    for (std::size_t node = 0; node < asset_.nodes.size(); ++node) {
        if (!reachable[node]) {
            continue;
        }
        mapping[node] = static_cast<int>(scene_.nodes.size());
        scene_.nodes.emplace_back();
    }
    for (std::size_t node = 0; node < asset_.nodes.size(); ++node) {
        if (!reachable[node]) {
            continue;
        }
        const NodeData& source = asset_.nodes[node];
        LoadedNode& loaded = scene_.nodes[static_cast<std::size_t>(mapping[node])];
        loaded.name = source.name;
        loaded.local = source.local;
        loaded.parent = source.parent >= 0 ? mapping[static_cast<std::size_t>(source.parent)] : -1;
        loaded.mesh = source.has_mesh ? static_cast<int>(source.mesh) : -1;
        for (std::size_t child : source.children) {
            loaded.children.push_back(mapping[child]);
        }
        if (source.has_camera) {
            const CameraData& camera = asset_.cameras[source.camera];
            loaded.has_camera = true;
            loaded.camera.orthographic = camera.type == CameraData::Type::Orthographic;
            loaded.camera.yfov = static_cast<float>(camera.yfov);
            loaded.camera.znear = static_cast<float>(camera.znear);
            loaded.camera.zfar = static_cast<float>(camera.zfar);
            loaded.camera.has_zfar = camera.has_zfar;
            loaded.camera.aspect_ratio = static_cast<float>(camera.aspect_ratio);
            loaded.camera.has_aspect_ratio = camera.has_aspect_ratio;
            loaded.camera.xmag = static_cast<float>(camera.xmag);
            loaded.camera.ymag = static_cast<float>(camera.ymag);
        }
    }
    for (std::size_t root : scene.nodes) {
        scene_.roots.push_back(mapping[root]);
    }

    // The first camera encountered in scene traversal is the active camera.
    std::vector<bool> visited(asset_.nodes.size(), false);
    std::vector<std::size_t> camera_stack(scene.nodes.rbegin(), scene.nodes.rend());
    while (!camera_stack.empty() && scene_.active_camera < 0) {
        const std::size_t node = camera_stack.back();
        camera_stack.pop_back();
        if (visited[node]) {
            continue;
        }
        visited[node] = true;
        if (asset_.nodes[node].has_camera) {
            scene_.active_camera = mapping[node];
        }
        const auto& children = asset_.nodes[node].children;
        for (auto child = children.rbegin(); child != children.rend(); ++child) {
            camera_stack.push_back(*child);
        }
    }
    if (scene_.active_camera < 0) {
        synthesize_camera();
    }
    synthesize_key_light();
    return true;
}

void Loader::synthesize_camera() {
    const SceneSphere sphere = scene_sphere(scene_);
    const Vec3 center = sphere.center;
    const float radius = sphere.radius;

    constexpr float kFieldOfView = 0.785398163f;
    const Vec3 direction = Vec3{1.0f, 0.8f, 1.0f}.normalized();
    const float distance = radius / std::sin(kFieldOfView * 0.5f) * 1.15f;
    const Vec3 eye = center + direction * (distance + radius);

    LoadedNode camera_node;
    camera_node.name = "Aurora synthesized camera";
    camera_node.local.translation = eye;
    camera_node.local.rotation =
        orientation_from_forward(direction * -1.0f, Vec3{0.0f, 1.0f, 0.0f});
    camera_node.has_camera = true;
    camera_node.camera.yfov = kFieldOfView;
    camera_node.camera.znear = std::max(radius * 0.01f, 0.001f);
    camera_node.camera.zfar = distance + radius * 3.0f + 1.0f;
    camera_node.camera.has_zfar = true;
    camera_node.camera.orthographic = false;
    append_root(scene_, std::move(camera_node));
    scene_.active_camera = static_cast<int>(scene_.nodes.size() - 1);
}

void Loader::synthesize_key_light() {
    for (const LoadedNode& node : scene_.nodes) {
        if (node.has_light) {
            return;
        }
    }

    // run() synthesizes a camera before this, so the active camera is always
    // present. The key light sits above and in front of it and shines down at
    // the scene; only its direction matters for a directional light, while the
    // translation keeps the scene graph readable.
    const std::vector<Mat4> world = world_transforms(scene_);
    const Mat4& camera = world[static_cast<std::size_t>(scene_.active_camera)];
    const Vec3 position = camera.transform_point(Vec3{});
    Vec3 forward = Vec3{-camera[2].x, -camera[2].y, -camera[2].z}.normalized();
    Vec3 up = Vec3{camera[1].x, camera[1].y, camera[1].z}.normalized();
    if (forward.length() < 1e-5f) {
        forward = {0.0f, 0.0f, -1.0f};
    }
    if (up.length() < 1e-5f) {
        up = {0.0f, 1.0f, 0.0f};
    }

    const Vec3 direction = (forward - up * 0.6f).normalized();

    // Calibration target (ADR-0007): a white surface facing the light reads
    // about 0.8 linear under the metallic-roughness diffuse response, which is
    // intensity / pi for a white surface.
    constexpr float kKeyLightIntensity = 0.8f * 3.14159265f;

    LoadedNode light_node;
    light_node.name = "Aurora synthesized key light";
    light_node.local.translation = position + up + forward;
    light_node.local.rotation = orientation_from_forward(direction, up);
    light_node.has_light = true;
    light_node.light.color = {1.0f, 1.0f, 1.0f};
    light_node.light.intensity = kKeyLightIntensity;
    light_node.light.cast_shadows = true;
    append_root(scene_, std::move(light_node));
}

}  // namespace

namespace {

LoadStatus adapt_asset(const GltfAsset& asset, LoadedScene& scene, std::string& error) {
    scene.warnings = asset.warnings;
    Loader loader(asset, scene, error);
    if (!loader.run()) {
        return LoadStatus::AssetError;
    }
    return LoadStatus::Ok;
}

}  // namespace

LoadStatus load_scene_file(const std::filesystem::path& path, LoadedScene& scene,
                           std::string& error) {
    error.clear();
    scene = LoadedScene{};
    GltfAsset asset;
    bool io_error = false;
    if (!parse_gltf_file(path, asset, error, io_error)) {
        return io_error ? LoadStatus::IoError : LoadStatus::AssetError;
    }
    return adapt_asset(asset, scene, error);
}

LoadStatus load_scene_bytes(std::span<const std::uint8_t> bytes,
                            const std::filesystem::path& base_directory, LoadedScene& scene,
                            std::string& error) {
    error.clear();
    scene = LoadedScene{};
    GltfAsset asset;
    bool io_error = false;
    if (!parse_gltf_bytes(bytes, base_directory, asset, error, io_error)) {
        return io_error ? LoadStatus::IoError : LoadStatus::AssetError;
    }
    return adapt_asset(asset, scene, error);
}

std::vector<Mat4> world_transforms(const LoadedScene& scene) {
    std::vector<Mat4> world(scene.nodes.size());
    std::vector<bool> computed(scene.nodes.size(), false);
    std::function<void(std::size_t)> compute = [&](std::size_t index) {
        if (computed[index]) {
            return;
        }
        computed[index] = true;
        const LoadedNode& node = scene.nodes[index];
        if (node.parent >= 0 && static_cast<std::size_t>(node.parent) < scene.nodes.size()) {
            compute(static_cast<std::size_t>(node.parent));
            world[index] = world[static_cast<std::size_t>(node.parent)] * node.local.matrix();
        } else {
            world[index] = node.local.matrix();
        }
    };
    for (std::size_t index = 0; index < scene.nodes.size(); ++index) {
        compute(index);
    }
    return world;
}

SceneSphere scene_sphere(const LoadedScene& scene) {
    const std::vector<Mat4> world = world_transforms(scene);
    return scene_sphere(scene, world);
}

SceneSphere scene_sphere(const LoadedScene& scene, std::span<const Mat4> world) {
    SceneSphere sphere;
    if (world.size() != scene.nodes.size()) {
        return sphere;
    }

    Vec3 minimum{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
                 std::numeric_limits<float>::max()};
    Vec3 maximum{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(),
                 std::numeric_limits<float>::lowest()};
    bool have_bounds = false;
    for (std::size_t node_index = 0; node_index < scene.nodes.size(); ++node_index) {
        const LoadedNode& node = scene.nodes[node_index];
        if (node.mesh < 0 || static_cast<std::size_t>(node.mesh) >= scene.meshes.size()) {
            continue;
        }
        const Mat4& matrix = world[node_index];
        for (const LoadedPrimitive& primitive :
             scene.meshes[static_cast<std::size_t>(node.mesh)].primitives) {
            for (const LoadedVertex& vertex : primitive.vertices) {
                const Vec3 point = matrix.transform_point(vertex.position);
                minimum.x = std::min(minimum.x, point.x);
                minimum.y = std::min(minimum.y, point.y);
                minimum.z = std::min(minimum.z, point.z);
                maximum.x = std::max(maximum.x, point.x);
                maximum.y = std::max(maximum.y, point.y);
                maximum.z = std::max(maximum.z, point.z);
                have_bounds = true;
            }
        }
    }
    if (!have_bounds) {
        return sphere;
    }
    sphere.center = (minimum + maximum) * 0.5f;
    const float radius = ((maximum - minimum) * 0.5f).length();
    sphere.radius = std::max(radius, 1e-4f);
    return sphere;
}

}  // namespace aurora::asset
