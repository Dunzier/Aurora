#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "asset/gltf.hpp"
#include "asset/loader.hpp"
#include "harness.hpp"

namespace {

using aurora::asset::LoadedScene;
using aurora::asset::LoadStatus;

std::string base64_encode(std::span<const std::uint8_t> bytes) {
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string output;
    std::uint32_t accumulator = 0;
    int bits = 0;
    for (std::uint8_t byte : bytes) {
        accumulator = (accumulator << 8U) | byte;
        bits += 8;
        while (bits >= 6) {
            bits -= 6;
            output.push_back(kAlphabet[(accumulator >> bits) & 0x3FU]);
        }
    }
    if (bits > 0) {
        output.push_back(kAlphabet[(accumulator << (6 - bits)) & 0x3FU]);
    }
    while (output.size() % 4 != 0) {
        output.push_back('=');
    }
    return output;
}

std::string data_uri(std::span<const std::uint8_t> bytes, std::string_view mime) {
    return "data:" + std::string(mime) + ";base64," + base64_encode(bytes);
}

std::vector<std::uint8_t> float_bytes(std::initializer_list<float> values) {
    std::vector<std::uint8_t> bytes(values.size() * sizeof(float));
    std::size_t offset = 0;
    for (float value : values) {
        std::memcpy(bytes.data() + offset, &value, sizeof(float));
        offset += sizeof(float);
    }
    return bytes;
}

std::vector<std::uint8_t> triangle_buffer() {
    std::vector<std::uint8_t> bytes =
        float_bytes({0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f});
    const std::uint16_t indices[] = {0, 1, 2};
    const auto* index_bytes = reinterpret_cast<const std::uint8_t*>(indices);
    bytes.insert(bytes.end(), index_bytes, index_bytes + sizeof(indices));
    return bytes;
}

std::string triangle_asset(std::string_view attributes = R"({"POSITION":0})",
                           std::string_view primitive_extra = R"("indices":1)",
                           std::string_view root_extra = "", std::string_view material_json = "") {
    const std::vector<std::uint8_t> buffer = triangle_buffer();
    return std::string(R"({"asset":{"version":"2.0"},)") +
           R"("scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],)" +
           R"("meshes":[{"primitives":[{"attributes":)" + std::string(attributes) + "," +
           std::string(primitive_extra) + "}]}]," + R"("buffers":[{"uri":")" +
           data_uri(buffer, "application/octet-stream") + R"(","byteLength":42}],)" +
           R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)" +
           R"({"buffer":0,"byteOffset":36,"byteLength":6}],)" +
           R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",)" +
           R"("min":[0,0,0],"max":[1,1,0]},)" +
           R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}])" +
           std::string(material_json) + std::string(root_extra) + "}";
}

// A three-vertex asset with POSITION, TEXCOORD_0, and indices, for material
// tests that need a UV set but no other attributes.
std::string triangle_with_uv0_asset(std::string_view material_json, std::string_view root_extra) {
    std::vector<std::uint8_t> buffer = float_bytes(
        {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f});
    const std::uint16_t indices[] = {0, 1, 2};
    const auto* index_bytes = reinterpret_cast<const std::uint8_t*>(indices);
    buffer.insert(buffer.end(), index_bytes, index_bytes + sizeof(indices));
    return std::string(R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],)"
                       R"("nodes":[{"mesh":0}],"meshes":[{"primitives":[)"
                       R"({"attributes":{"POSITION":0,"TEXCOORD_0":1},"indices":2,"material":0})"
                       R"(]}])") +
           std::string(material_json) + std::string(root_extra) + R"(,"buffers":[{"uri":")" +
           data_uri(buffer, "application/octet-stream") +
           R"(","byteLength":66}],)"
           R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
           R"({"buffer":0,"byteOffset":36,"byteLength":24},)"
           R"({"buffer":0,"byteOffset":60,"byteLength":6}],)"
           R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",)"
           R"("min":[0,0,0],"max":[1,1,0]},)"
           R"({"bufferView":1,"componentType":5126,"count":3,"type":"VEC2"},)"
           R"({"bufferView":2,"componentType":5123,"count":3,"type":"SCALAR"}]})";
}

std::vector<std::uint8_t> read_bytes(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return {};
    }
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file),
                                     std::istreambuf_iterator<char>());
}

std::filesystem::path assets_dir() {
    return std::filesystem::path(AURORA_ASSETS_DIR);
}

std::filesystem::path fixtures_dir() {
    return std::filesystem::path(AURORA_TEST_FIXTURES_DIR);
}

LoadStatus load_json(const std::string& json, LoadedScene& scene, std::string& error) {
    return aurora::asset::load_scene_bytes(
        std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(json.data()),
                                      json.size()),
        std::filesystem::path("."), scene, error);
}

LoadStatus load_asset(const std::string& relative, LoadedScene& scene, std::string& error) {
    return aurora::asset::load_scene_file(assets_dir() / relative, scene, error);
}

bool warning_contains(const LoadedScene& scene, std::string_view text) {
    for (const std::string& warning : scene.warnings) {
        if (warning.find(text) != std::string::npos) {
            return true;
        }
    }
    return false;
}

}  // namespace

AURORA_TEST(gltf_loads_triangle_with_a_synthesized_camera) {
    LoadedScene scene;
    std::string error;
    const LoadStatus status = load_asset("Triangle/glTF/Triangle.gltf", scene, error);

    CHECK(status == LoadStatus::Ok);
    CHECK_STR_EQ(error, "");
    CHECK_EQ(scene.meshes.size(), std::size_t{1});
    CHECK_EQ(scene.meshes[0].primitives.size(), std::size_t{1});
    const auto& primitive = scene.meshes[0].primitives[0];
    CHECK_EQ(primitive.vertices.size(), std::size_t{3});
    CHECK_EQ(primitive.indices.size(), std::size_t{3});
    CHECK(primitive.indices == (std::vector<std::uint32_t>{0, 1, 2}));
    CHECK_EQ(primitive.vertices[1].position.x, 1.0f);
    CHECK_EQ(primitive.vertices[2].position.y, 1.0f);
    CHECK_EQ(scene.materials.size(), std::size_t{1});
    CHECK_EQ(scene.materials[0].base_color.x, 1.0f);
    CHECK_EQ(scene.materials[0].base_color.w, 1.0f);
    CHECK_EQ(scene.materials[0].metallic, 1.0f);
    CHECK_EQ(scene.materials[0].roughness, 1.0f);
    CHECK_EQ(scene.materials[0].normal_scale, 1.0f);
    CHECK_EQ(scene.materials[0].occlusion_strength, 1.0f);
    CHECK_EQ(scene.materials[0].emissive.x, 0.0f);
    CHECK_EQ(scene.materials[0].emissive.y, 0.0f);
    CHECK(!scene.materials[0].base_color_texture.has_texture);
    CHECK(!scene.materials[0].metallic_roughness_texture.has_texture);
    CHECK(!scene.materials[0].normal_texture.has_texture);
    CHECK(!scene.materials[0].occlusion_texture.has_texture);
    CHECK(!scene.materials[0].emissive_texture.has_texture);
    // The mesh node, the synthesized camera, and the synthesized key light.
    CHECK_EQ(scene.nodes.size(), std::size_t{3});
    CHECK_EQ(scene.roots.size(), std::size_t{3});
    CHECK(scene.active_camera >= 0);
    CHECK(scene.nodes[static_cast<std::size_t>(scene.active_camera)].has_camera);
    CHECK(scene.nodes[0].mesh == 0);
    CHECK(!scene.nodes[0].has_camera);
}

AURORA_TEST(gltf_loads_the_solid_acceptance_fixture) {
    LoadedScene scene;
    std::string error;
    const LoadStatus status = load_asset("fixtures/solid.glb", scene, error);

    CHECK(status == LoadStatus::Ok);
    CHECK_STR_EQ(error, "");
    CHECK_EQ(scene.meshes.size(), std::size_t{1});
    CHECK_EQ(scene.meshes[0].primitives.size(), std::size_t{1});
    CHECK_EQ(scene.meshes[0].primitives[0].vertices.size(), std::size_t{4});
    CHECK_EQ(scene.meshes[0].primitives[0].indices.size(), std::size_t{6});
    CHECK_EQ(scene.materials.size(), std::size_t{1});
    CHECK_NEAR(scene.materials[0].base_color.x, 1.0, 1e-6);
    CHECK_NEAR(scene.materials[0].base_color.y, 0.0, 1e-6);
    CHECK_NEAR(scene.materials[0].base_color.z, 0.0, 1e-6);
    CHECK_NEAR(scene.materials[0].base_color.w, 1.0, 1e-6);
    CHECK(!scene.materials[0].base_color_texture.has_texture);
    CHECK(scene.active_camera >= 0);
    CHECK(scene.nodes[static_cast<std::size_t>(scene.active_camera)].has_camera);
}

AURORA_TEST(gltf_loads_the_ibl_occlusion_fixture) {
    LoadedScene scene;
    std::string error;
    const LoadStatus status = load_asset("fixtures/ibl-occlusion.glb", scene, error);

    CHECK(status == LoadStatus::Ok);
    CHECK_STR_EQ(error, "");
    CHECK_EQ(scene.materials.size(), std::size_t{1});
    CHECK_EQ(scene.textures.size(), std::size_t{1});
    if (scene.materials.size() != 1 || scene.textures.size() != 1) {
        return;
    }
    const auto& material = scene.materials[0];
    CHECK_NEAR(material.base_color.x, 0.8, 1e-6);
    CHECK_NEAR(material.metallic, 0.0, 1e-6);
    CHECK_NEAR(material.roughness, 1.0, 1e-6);
    CHECK_NEAR(material.occlusion_strength, 1.0, 1e-6);
    CHECK(material.occlusion_texture.has_texture);
    CHECK_EQ(material.occlusion_texture.tex_coord, 0);
    CHECK(material.occlusion_texture.color_space == aurora::asset::TextureColorSpace::Linear);

    // The occlusion strip is two black texels followed by two white ones.
    const auto& image = scene.textures[0].image;
    CHECK_EQ(image.width, 4U);
    CHECK_EQ(image.height, 1U);
    CHECK_EQ(image.pixels.size(), std::size_t{16});
    if (image.pixels.size() == 16) {
        CHECK_EQ(image.pixels[0], 0);
        CHECK_EQ(image.pixels[12], 255);
    }
    CHECK(scene.active_camera >= 0);
}

AURORA_TEST(gltf_loads_box_textured_glb) {
    LoadedScene scene;
    std::string error;
    const LoadStatus status = load_asset("BoxTextured/glTF-Binary/BoxTextured.glb", scene, error);

    CHECK(status == LoadStatus::Ok);
    CHECK_STR_EQ(error, "");
    CHECK_EQ(scene.meshes.size(), std::size_t{1});
    CHECK_EQ(scene.meshes[0].primitives.size(), std::size_t{1});
    const auto& primitive = scene.meshes[0].primitives[0];
    CHECK_EQ(primitive.vertices.size(), std::size_t{24});
    CHECK_EQ(primitive.indices.size(), std::size_t{36});
    CHECK_EQ(primitive.material, std::size_t{0});
    CHECK_EQ(scene.materials.size(), std::size_t{1});
    CHECK(scene.materials[0].base_color_texture.has_texture);
    CHECK_EQ(scene.textures.size(), std::size_t{1});
    CHECK_EQ(scene.textures[0].image.width, 256U);
    CHECK_EQ(scene.textures[0].image.height, 256U);
    CHECK(scene.textures[0].sampler.mag_filter == aurora::asset::FilterMode::Linear);
    CHECK(scene.textures[0].sampler.min_filter == aurora::asset::FilterMode::Nearest);
    CHECK(scene.textures[0].sampler.mipmap == aurora::asset::MipmapMode::Linear);
    CHECK(scene.textures[0].sampler.wrap_s == aurora::asset::WrapMode::Repeat);
    // Two asset nodes, the synthesized camera, and the synthesized key light.
    CHECK_EQ(scene.nodes.size(), std::size_t{4});
    CHECK_EQ(scene.nodes[0].children.size(), std::size_t{1});
    CHECK_EQ(scene.nodes[0].children[0], 1);
    CHECK_EQ(scene.nodes[1].mesh, 0);
    CHECK(scene.active_camera == 2);
    CHECK(scene.warnings.empty());
}

AURORA_TEST(gltf_loads_simple_texture_with_mirrored_repeat) {
    LoadedScene scene;
    std::string error;
    const LoadStatus status = load_asset("SimpleTexture/glTF/SimpleTexture.gltf", scene, error);

    CHECK(status == LoadStatus::Ok);
    CHECK_EQ(scene.textures.size(), std::size_t{1});
    CHECK_EQ(scene.textures[0].image.width, 256U);
    CHECK(scene.textures[0].sampler.wrap_s == aurora::asset::WrapMode::MirroredRepeat);
    CHECK(scene.textures[0].sampler.wrap_t == aurora::asset::WrapMode::MirroredRepeat);
    CHECK(scene.textures[0].sampler.min_filter == aurora::asset::FilterMode::Linear);
    CHECK(scene.textures[0].sampler.mipmap == aurora::asset::MipmapMode::Linear);
    CHECK(scene.materials[0].base_color_texture.has_texture);
    CHECK_EQ(scene.meshes[0].primitives[0].vertices.size(), std::size_t{4});
    CHECK_EQ(scene.meshes[0].primitives[0].indices.size(), std::size_t{6});
}

AURORA_TEST(gltf_applies_sparse_accessor_substitution) {
    LoadedScene scene;
    std::string error;
    const LoadStatus status =
        load_asset("SimpleSparseAccessor/glTF/SimpleSparseAccessor.gltf", scene, error);

    CHECK(status == LoadStatus::Ok);
    CHECK_EQ(scene.meshes[0].primitives[0].vertices.size(), std::size_t{14});
    const auto& vertices = scene.meshes[0].primitives[0].vertices;
    CHECK_EQ(vertices[8].position.x, 1.0f);
    CHECK_EQ(vertices[8].position.y, 2.0f);
    CHECK_EQ(vertices[10].position.x, 3.0f);
    CHECK_EQ(vertices[10].position.y, 3.0f);
    CHECK_EQ(vertices[12].position.x, 5.0f);
    CHECK_EQ(vertices[12].position.y, 4.0f);
    CHECK_EQ(scene.meshes[0].primitives[0].indices.size(), std::size_t{36});
}

AURORA_TEST(gltf_decomposes_node_matrices_into_trs) {
    const std::string json = R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],)"
                             R"("nodes":[{"matrix":[0,0,-2,0,0,3,0,0,4,0,0,0,1,2,3,1]}]})";
    LoadedScene scene;
    std::string error;
    CHECK(load_json(json, scene, error) == LoadStatus::Ok);

    // The asset node, the synthesized camera, and the synthesized key light.
    CHECK_EQ(scene.nodes.size(), std::size_t{3});
    const aurora::Transform& transform = scene.nodes[0].local;
    CHECK_NEAR(transform.translation.x, 1.0, 1e-6);
    CHECK_NEAR(transform.translation.y, 2.0, 1e-6);
    CHECK_NEAR(transform.translation.z, 3.0, 1e-6);
    CHECK_NEAR(transform.scale.x, 2.0, 1e-6);
    CHECK_NEAR(transform.scale.y, 3.0, 1e-6);
    CHECK_NEAR(transform.scale.z, 4.0, 1e-6);
    const aurora::Quat expected = aurora::Quat::from_axis_angle({0.0f, 1.0f, 0.0f}, 1.5707963f);
    CHECK_NEAR(std::abs(transform.rotation.x), std::abs(expected.x), 1e-5);
    CHECK_NEAR(std::abs(transform.rotation.y), std::abs(expected.y), 1e-5);
    CHECK_NEAR(std::abs(transform.rotation.z), std::abs(expected.z), 1e-5);
    CHECK_NEAR(std::abs(transform.rotation.w), std::abs(expected.w), 1e-5);
}

AURORA_TEST(gltf_rejects_structural_failures) {
    struct Case {
        const char* name;
        std::string json;
        const char* message;
    };
    const std::string shear = R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],)"
                              R"("nodes":[{"matrix":[1,0,0,0,1,1,0,0,0,0,1,0,0,0,0,1]}]})";
    const std::string both_matrix_and_trs =
        R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],)"
        R"("nodes":[{"matrix":[1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1],"translation":[1,2,3]}]})";
    const std::string required_extension =
        R"({"asset":{"version":"2.0"},"extensionsRequired":["KHR_texture_transform"],)"
        R"("scenes":[{"nodes":[]}]})";
    const std::string newer_version =
        R"({"asset":{"version":"2.0","minVersion":"2.1"},"scenes":[{"nodes":[]}]})";
    const std::string no_scenes = R"({"asset":{"version":"2.0"}})";
    const std::string no_position =
        R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],)"
        R"("meshes":[{"primitives":[{"attributes":{}}]}]})";
    const std::string network_uri =
        R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],)"
        R"("buffers":[{"uri":"https://example.com/triangle.bin","byteLength":36}],)"
        R"("bufferViews":[{"buffer":0,"byteLength":36}],)"
        R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",)"
        R"("min":[0,0,0],"max":[1,1,0]}]})";
    const std::string traversal_uri =
        R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],)"
        R"("buffers":[{"uri":"../triangle.bin","byteLength":36}],)"
        R"("bufferViews":[{"buffer":0,"byteLength":36}],)"
        R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",)"
        R"("min":[0,0,0],"max":[1,1,0]}]})";

    const Case cases[] = {
        {"shear matrix", shear, "not decomposable"},
        {"matrix and TRS", both_matrix_and_trs, "both a matrix and TRS"},
        {"required extension", required_extension, "KHR_texture_transform"},
        {"minVersion 2.1", newer_version, "exceeds glTF 2.0"},
        {"no scenes", no_scenes, "no scenes"},
        {"missing POSITION", no_position, "POSITION"},
        {"network URI", network_uri, "scheme"},
        {"traversal URI", traversal_uri, "escapes"},
    };
    for (const Case& expected : cases) {
        LoadedScene scene;
        std::string error;
        const LoadStatus status = load_json(expected.json, scene, error);
        CHECK(status == LoadStatus::AssetError);
        CHECK(error.find(expected.message) != std::string::npos);
    }
}

AURORA_TEST(gltf_rejects_percent_encoded_absolute_and_traversal_uris) {
    const auto asset_with_uri = [](const char* uri) {
        return std::string(R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],)"
                           R"("nodes":[{"mesh":0}],"meshes":[{"primitives":[)"
                           R"({"attributes":{"POSITION":0}}]}],)"
                           R"("buffers":[{"uri":")") +
               uri +
               R"(","byteLength":36}],)"
               R"("bufferViews":[{"buffer":0,"byteLength":36}],)"
               R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,)"
               R"("type":"VEC3","min":[0,0,0],"max":[1,1,0]}]})";
    };
    const char* encoded[] = {
        "%2e%2e%2fsecret.bin",
        "%5C%5Cserver%5Cshare%5Cfile.bin",
        "C%3A%5Cfile.bin",
    };
    for (const char* uri : encoded) {
        LoadedScene scene;
        std::string error;
        CHECK(load_json(asset_with_uri(uri), scene, error) == LoadStatus::AssetError);
        CHECK(error.find("absolute") != std::string::npos ||
              error.find("escapes") != std::string::npos);
    }
}

AURORA_TEST(gltf_checks_position_bounds_against_the_data) {
    std::string json = triangle_asset();
    const std::string expected = R"("min":[0,0,0],"max":[1,1,0])";
    const std::size_t position = json.find(expected);
    CHECK(position != std::string::npos);
    json.replace(position, expected.size(), R"("min":[0,0,0],"max":[2,1,0])");
    LoadedScene scene;
    std::string error;
    CHECK(load_json(json, scene, error) == LoadStatus::AssetError);
    CHECK(error.find("min/max") != std::string::npos);

    json = triangle_asset();
    const std::string valid_bounds = R"("min":[0,0,0],"max":[1,1,0])";
    const std::size_t bounds = json.find(valid_bounds);
    CHECK(bounds != std::string::npos);
    json.replace(bounds, valid_bounds.size(), R"("min":[2,0,0],"max":[1,1,0])");
    CHECK(load_json(json, scene, error) == LoadStatus::AssetError);
    CHECK(error.find("min exceeds") != std::string::npos);
}

AURORA_TEST(gltf_degrades_unsupported_image_mime_types) {
    const std::vector<std::uint8_t> image =
        read_bytes(fixtures_dir() / "pngsuite" / "basn2c08.png");
    const std::string root_extra = R"(,"textures":[{"source":0}],"images":[{"uri":")" +
                                   data_uri(image, "image/png") + R"(","mimeType":"image/ktx2"}])";
    const std::string material =
        R"(,"materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}])";
    const std::string json =
        triangle_asset(R"({"POSITION":0})", R"("indices":1,"material":0)", root_extra, material);
    LoadedScene scene;
    std::string error;
    CHECK(load_json(json, scene, error) == LoadStatus::Ok);
    CHECK(!scene.materials[0].base_color_texture.has_texture);
    CHECK(scene.textures.empty());
    CHECK(warning_contains(scene, "ignored"));
}

AURORA_TEST(gltf_reports_io_and_asset_failures_separately) {
    LoadedScene scene;
    std::string error;
    CHECK(aurora::asset::load_scene_file(assets_dir() / "missing.glb", scene, error) ==
          LoadStatus::IoError);
    CHECK(!error.empty());

    const std::string malformed = "this is not JSON";
    CHECK(load_json(malformed, scene, error) == LoadStatus::AssetError);
    CHECK(!error.empty());
}

AURORA_TEST(gltf_skips_unsupported_primitive_modes_with_a_warning) {
    const std::string json = triangle_asset(R"({"POSITION":0})", R"("mode":1)");
    LoadedScene scene;
    std::string error;
    const LoadStatus status = load_json(json, scene, error);
    if (status != LoadStatus::Ok) {
        std::fprintf(stderr, "unsupported mode asset failed: %s\n%s\n", error.c_str(),
                     json.c_str());
    }
    CHECK(status == LoadStatus::Ok);
    CHECK_EQ(scene.meshes.size(), std::size_t{1});
    CHECK(scene.meshes[0].primitives.empty());
    CHECK(warning_contains(scene, "mode 1"));
}

AURORA_TEST(gltf_reads_vertex_colours_and_normalizes_them) {
    std::vector<std::uint8_t> buffer =
        float_bytes({0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f});
    const std::uint8_t colors[] = {255, 0, 0, 255, 0, 255, 0, 128, 0, 0, 255, 255};
    buffer.insert(buffer.end(), colors, colors + sizeof(colors));
    const std::string json =
        R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0,"COLOR_0":1}}]}],)"
        R"("buffers":[{"uri":")" +
        data_uri(buffer, "application/octet-stream") +
        R"(","byteLength":48}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
        R"({"buffer":0,"byteOffset":36,"byteLength":12}],)"
        R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",)"
        R"("min":[0,0,0],"max":[1,1,0]},)"
        R"({"bufferView":1,"componentType":5121,"normalized":true,"count":3,"type":"VEC4"}]})";
    LoadedScene scene;
    std::string error;
    CHECK(load_json(json, scene, error) == LoadStatus::Ok);
    const auto& vertices = scene.meshes[0].primitives[0].vertices;
    CHECK_NEAR(vertices[0].color.x, 1.0, 1e-6);
    CHECK_NEAR(vertices[0].color.y, 0.0, 1e-6);
    CHECK_NEAR(vertices[1].color.y, 1.0, 1e-6);
    CHECK_NEAR(vertices[1].color.w, 128.0 / 255.0, 1e-6);
    CHECK_NEAR(vertices[2].color.z, 1.0, 1e-6);
}

AURORA_TEST(gltf_selects_the_uv_set_named_by_the_material) {
    std::vector<std::uint8_t> buffer =
        float_bytes({0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f});
    const std::vector<std::uint8_t> uv0 = float_bytes({0.75f, 0.25f, 0.75f, 0.25f, 0.75f, 0.25f});
    const std::vector<std::uint8_t> uv1 = float_bytes({0.25f, 0.5f, 0.25f, 0.5f, 0.25f, 0.5f});
    buffer.insert(buffer.end(), uv0.begin(), uv0.end());
    buffer.insert(buffer.end(), uv1.begin(), uv1.end());
    const std::vector<std::uint8_t> image =
        read_bytes(fixtures_dir() / "pngsuite" / "basn2c08.png");
    CHECK(!image.empty());

    const std::string json =
        R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1,)"
        R"("TEXCOORD_1":2},"material":0}]}],)"
        R"("materials":[{"pbrMetallicRoughness":{"baseColorTexture":)"
        R"({"index":0,"texCoord":1}}}],)"
        R"("textures":[{"source":0}],"images":[{"uri":")" +
        data_uri(image, "image/png") +
        R"("}],)"
        R"("buffers":[{"uri":")" +
        data_uri(buffer, "application/octet-stream") +
        R"(","byteLength":84}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
        R"({"buffer":0,"byteOffset":36,"byteLength":24},)"
        R"({"buffer":0,"byteOffset":60,"byteLength":24}],)"
        R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",)"
        R"("min":[0,0,0],"max":[1,1,0]},)"
        R"({"bufferView":1,"componentType":5126,"count":3,"type":"VEC2"},)"
        R"({"bufferView":2,"componentType":5126,"count":3,"type":"VEC2"}]})";
    LoadedScene scene;
    std::string error;
    CHECK(load_json(json, scene, error) == LoadStatus::Ok);
    CHECK_EQ(scene.textures.size(), std::size_t{1});
    CHECK_EQ(scene.textures[0].image.width, 32U);
    CHECK_EQ(scene.materials[0].base_color_texture.tex_coord, 1);
    CHECK(scene.materials[0].base_color_texture.has_texture);
    const auto& vertices = scene.meshes[0].primitives[0].vertices;
    CHECK_NEAR(vertices[0].uv1.x, 0.25, 1e-6);
    CHECK_NEAR(vertices[0].uv1.y, 0.5, 1e-6);
}

AURORA_TEST(gltf_degrades_to_base_colour_when_tuv1_is_missing) {
    const std::vector<std::uint8_t> image =
        read_bytes(fixtures_dir() / "pngsuite" / "basn2c08.png");
    const std::string json =
        R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"material":0}]}],)"
        R"("materials":[{"pbrMetallicRoughness":{"baseColorTexture":)"
        R"({"index":0,"texCoord":1}}}],)"
        R"("textures":[{"source":0}],"images":[{"uri":")" +
        data_uri(image, "image/png") +
        R"("}],)"
        R"("buffers":[{"uri":")" +
        data_uri(triangle_buffer(), "application/octet-stream") +
        R"(","byteLength":42}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
        R"({"buffer":0,"byteOffset":36,"byteLength":6}],)"
        R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",)"
        R"("min":[0,0,0],"max":[1,1,0]},)"
        R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]})";
    LoadedScene scene;
    std::string error;
    CHECK(load_json(json, scene, error) == LoadStatus::Ok);
    CHECK_EQ(scene.materials.size(), std::size_t{2});
    CHECK(scene.materials[0].base_color_texture.has_texture);
    CHECK(!scene.materials[1].base_color_texture.has_texture);
    CHECK_EQ(scene.meshes[0].primitives[0].material, std::size_t{1});
    CHECK(warning_contains(scene, "TEXCOORD_1"));
}

AURORA_TEST(gltf_degrades_when_the_material_uv_set_is_missing) {
    const std::vector<std::uint8_t> image =
        read_bytes(fixtures_dir() / "pngsuite" / "basn2c08.png");
    const std::string root_extra = R"(,"textures":[{"source":0}],"images":[{"uri":")" +
                                   data_uri(image, "image/png") + R"("}])";
    const std::string material =
        R"(,"materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}])";
    const std::string json =
        triangle_asset(R"({"POSITION":0})", R"("indices":1,"material":0)", root_extra, material);
    LoadedScene scene;
    std::string error;
    CHECK(load_json(json, scene, error) == LoadStatus::Ok);
    CHECK_EQ(scene.materials.size(), std::size_t{2});
    CHECK(scene.materials[0].base_color_texture.has_texture);
    CHECK(!scene.materials[1].base_color_texture.has_texture);
    CHECK_EQ(scene.meshes[0].primitives[0].material, std::size_t{1});
    CHECK(warning_contains(scene, "TEXCOORD_0"));
}

AURORA_TEST(gltf_degrades_when_a_texture_cannot_be_decoded) {
    const std::string garbage = "not a png";
    const std::string json =
        R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"material":0}]}],)"
        R"("materials":[{"pbrMetallicRoughness":{"baseColorFactor":[0.5,0.25,0.75,1],)"
        R"("baseColorTexture":{"index":0}}}],)"
        R"("textures":[{"source":0}],"images":[{"uri":")" +
        data_uri(std::span<const std::uint8_t>(
                     reinterpret_cast<const std::uint8_t*>(garbage.data()), garbage.size()),
                 "image/png") +
        R"("}],)"
        R"("buffers":[{"uri":")" +
        data_uri(triangle_buffer(), "application/octet-stream") +
        R"(","byteLength":42}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
        R"({"buffer":0,"byteOffset":36,"byteLength":6}],)"
        R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",)"
        R"("min":[0,0,0],"max":[1,1,0]},)"
        R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]})";
    LoadedScene scene;
    std::string error;
    CHECK(load_json(json, scene, error) == LoadStatus::Ok);
    CHECK(scene.textures.empty());
    CHECK(!scene.materials[0].base_color_texture.has_texture);
    CHECK_NEAR(scene.materials[0].base_color.x, 0.5, 1e-6);
    CHECK(warning_contains(scene, "could not be decoded"));
}

AURORA_TEST(gltf_reads_material_alpha_and_double_siding) {
    const std::string json =
        triangle_asset(R"({"POSITION":0})", R"("indices":1,"material":0)", "",
                       R"(,"materials":[{"alphaMode":"MASK","alphaCutoff":0.25,)"
                       R"("doubleSided":true,"pbrMetallicRoughness":{)"
                       R"("baseColorFactor":[0.2,0.4,0.6,0.8]}}])");
    LoadedScene scene;
    std::string error;
    CHECK(load_json(json, scene, error) == LoadStatus::Ok);
    const auto& material = scene.materials[0];
    CHECK(material.alpha_mode == aurora::asset::AlphaMode::Mask);
    CHECK_NEAR(material.alpha_cutoff, 0.25, 1e-6);
    CHECK(material.double_sided);
    CHECK_NEAR(material.base_color.x, 0.2, 1e-6);
    CHECK_NEAR(material.base_color.w, 0.8, 1e-6);
}

AURORA_TEST(gltf_honours_orthographic_cameras) {
    const std::string json =
        R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"camera":0}],)"
        R"("cameras":[{"type":"orthographic","orthographic":)"
        R"({"xmag":2,"ymag":3,"znear":0.1,"zfar":100}}]})";
    LoadedScene scene;
    std::string error;
    CHECK(load_json(json, scene, error) == LoadStatus::Ok);
    // The camera node and the synthesized key light.
    CHECK_EQ(scene.nodes.size(), std::size_t{2});
    CHECK_EQ(scene.active_camera, 0);
    const auto& camera = scene.nodes[0].camera;
    CHECK(camera.orthographic);
    CHECK_NEAR(camera.xmag, 2.0, 1e-6);
    CHECK_NEAR(camera.ymag, 3.0, 1e-6);
    CHECK_NEAR(camera.znear, 0.1, 1e-6);
    CHECK_NEAR(camera.zfar, 100.0, 1e-6);
}

AURORA_TEST(glb_container_is_validated) {
    const std::vector<std::uint8_t> glb =
        read_bytes(assets_dir() / "BoxTextured/glTF-Binary/BoxTextured.glb");
    CHECK(!glb.empty());

    aurora::asset::GlbContents contents;
    std::string error;
    CHECK(aurora::asset::read_glb(glb, contents, error));
    CHECK(!contents.json.empty());
    CHECK(!contents.binary.empty());

    std::vector<std::uint8_t> truncated(glb.begin(), glb.end() - 4);
    CHECK(!aurora::asset::read_glb(truncated, contents, error));
    CHECK(error.find("length") != std::string::npos);

    std::vector<std::uint8_t> wrong_version = glb;
    wrong_version[4] = 1;
    CHECK(!aurora::asset::read_glb(wrong_version, contents, error));
    CHECK(error.find("version") != std::string::npos);

    std::vector<std::uint8_t> wrong_first_chunk = glb;
    wrong_first_chunk[16] = 0x42;
    CHECK(!aurora::asset::read_glb(wrong_first_chunk, contents, error));
    CHECK(error.find("first chunk") != std::string::npos);
}

AURORA_TEST(gltf_synthesizes_a_key_light_when_the_asset_has_none) {
    LoadedScene scene;
    std::string error;
    CHECK(load_asset("Triangle/glTF/Triangle.gltf", scene, error) == LoadStatus::Ok);
    CHECK_STR_EQ(error, "");

    const aurora::asset::LoadedNode* key_light = nullptr;
    std::size_t light_count = 0;
    std::size_t light_index = 0;
    for (std::size_t index = 0; index < scene.nodes.size(); ++index) {
        if (scene.nodes[index].has_light) {
            ++light_count;
            key_light = &scene.nodes[index];
            light_index = index;
        }
    }
    CHECK_EQ(light_count, std::size_t{1});
    if (key_light == nullptr) {
        return;
    }
    CHECK_STR_EQ(key_light->name, "Aurora synthesized key light");
    CHECK_EQ(key_light->parent, -1);
    CHECK_EQ(light_index, scene.nodes.size() - 1);
    CHECK_NEAR(key_light->light.color.x, 1.0, 1e-6);
    CHECK_NEAR(key_light->light.color.y, 1.0, 1e-6);
    CHECK_NEAR(key_light->light.color.z, 1.0, 1e-6);
    CHECK_NEAR(key_light->light.intensity, 0.8 * 3.14159265, 1e-5);
    CHECK(key_light->light.cast_shadows);

    // The Node's local -Z is the light direction: down and toward the scene
    // from above and in front of the synthesized camera.
    const aurora::Vec3 direction =
        key_light->local.rotation.rotate(aurora::Vec3{0.0f, 0.0f, -1.0f});
    CHECK(direction.y < 0.0f);
    CHECK(direction.z < 0.0f);
    CHECK_NEAR(direction.length(), 1.0, 1e-5);
}

AURORA_TEST(gltf_imports_metallic_roughness_materials_and_vertex_attributes) {
    std::vector<std::uint8_t> buffer = float_bytes(
        {// positions
         0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f,
         // normals
         0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f,
         // tangents
         1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f,
         // TEXCOORD_0
         0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f,
         // TEXCOORD_1
         0.25f, 0.5f, 0.75f, 0.5f, 0.25f, 1.0f,
         // COLOR_0
         1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 128.0f / 255.0f, 0.0f, 0.0f, 1.0f, 1.0f});
    const std::uint16_t indices[] = {0, 1, 2};
    const auto* index_bytes = reinterpret_cast<const std::uint8_t*>(indices);
    buffer.insert(buffer.end(), index_bytes, index_bytes + sizeof(indices));

    const std::vector<std::uint8_t> image =
        read_bytes(fixtures_dir() / "pngsuite" / "basn2c08.png");
    const std::string json =
        R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"TANGENT":2,)"
        R"("TEXCOORD_0":3,"TEXCOORD_1":4,"COLOR_0":5},"indices":6,"material":0}]}],)"
        R"("materials":[{"pbrMetallicRoughness":{)"
        R"("baseColorFactor":[0.2,0.3,0.4,0.8],)"
        R"("baseColorTexture":{"index":0,"texCoord":0},)"
        R"("metallicFactor":0.25,"roughnessFactor":0.5,)"
        R"("metallicRoughnessTexture":{"index":0,"texCoord":0}},)"
        R"("normalTexture":{"index":0,"scale":0.75,"texCoord":1},)"
        R"("occlusionTexture":{"index":0,"strength":0.4,"texCoord":1},)"
        R"("emissiveFactor":[0.1,0.2,0.3],)"
        R"("emissiveTexture":{"index":0,"texCoord":0}}],)"
        R"("textures":[{"source":0}],"images":[{"uri":")" +
        data_uri(image, "image/png") +
        R"("}],)"
        R"("buffers":[{"uri":")" +
        data_uri(buffer, "application/octet-stream") +
        R"(","byteLength":222}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
        R"({"buffer":0,"byteOffset":36,"byteLength":36},)"
        R"({"buffer":0,"byteOffset":72,"byteLength":48},)"
        R"({"buffer":0,"byteOffset":120,"byteLength":24},)"
        R"({"buffer":0,"byteOffset":144,"byteLength":24},)"
        R"({"buffer":0,"byteOffset":168,"byteLength":48},)"
        R"({"buffer":0,"byteOffset":216,"byteLength":6}],)"
        R"("accessors":[)"
        R"({"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",)"
        R"("min":[0,0,0],"max":[1,1,0]},)"
        R"({"bufferView":1,"componentType":5126,"count":3,"type":"VEC3"},)"
        R"({"bufferView":2,"componentType":5126,"count":3,"type":"VEC4"},)"
        R"({"bufferView":3,"componentType":5126,"count":3,"type":"VEC2"},)"
        R"({"bufferView":4,"componentType":5126,"count":3,"type":"VEC2"},)"
        R"({"bufferView":5,"componentType":5126,"count":3,"type":"VEC4"},)"
        R"({"bufferView":6,"componentType":5123,"count":3,"type":"SCALAR"}]})";

    LoadedScene scene;
    std::string error;
    CHECK(load_json(json, scene, error) == LoadStatus::Ok);
    CHECK_STR_EQ(error, "");
    CHECK_EQ(scene.textures.size(), std::size_t{1});
    CHECK_EQ(scene.materials.size(), std::size_t{1});
    const aurora::asset::LoadedMaterial& material = scene.materials[0];
    CHECK_NEAR(material.base_color.x, 0.2, 1e-6);
    CHECK_NEAR(material.base_color.w, 0.8, 1e-6);
    CHECK_NEAR(material.metallic, 0.25, 1e-6);
    CHECK_NEAR(material.roughness, 0.5, 1e-6);
    CHECK_NEAR(material.normal_scale, 0.75, 1e-6);
    CHECK_NEAR(material.occlusion_strength, 0.4, 1e-6);
    CHECK_NEAR(material.emissive.y, 0.2, 1e-6);

    CHECK(material.base_color_texture.has_texture);
    CHECK_EQ(material.base_color_texture.tex_coord, 0);
    CHECK(material.base_color_texture.color_space == aurora::asset::TextureColorSpace::Srgb);
    CHECK(material.metallic_roughness_texture.has_texture);
    CHECK_EQ(material.metallic_roughness_texture.tex_coord, 0);
    CHECK(material.metallic_roughness_texture.color_space ==
          aurora::asset::TextureColorSpace::Linear);
    CHECK(material.normal_texture.has_texture);
    CHECK_EQ(material.normal_texture.tex_coord, 1);
    CHECK(material.normal_texture.color_space == aurora::asset::TextureColorSpace::Linear);
    CHECK(material.occlusion_texture.has_texture);
    CHECK_EQ(material.occlusion_texture.tex_coord, 1);
    CHECK(material.occlusion_texture.color_space == aurora::asset::TextureColorSpace::Linear);
    CHECK(material.emissive_texture.has_texture);
    CHECK(material.emissive_texture.color_space == aurora::asset::TextureColorSpace::Srgb);

    CHECK_EQ(sizeof(aurora::asset::LoadedVertex), std::size_t{72});
    const auto& vertices = scene.meshes[0].primitives[0].vertices;
    CHECK_NEAR(vertices[0].normal.z, 1.0, 1e-6);
    CHECK_NEAR(vertices[0].tangent.x, 1.0, 1e-6);
    CHECK_NEAR(vertices[0].tangent.w, 1.0, 1e-6);
    CHECK_NEAR(vertices[1].uv.x, 1.0, 1e-6);
    CHECK_NEAR(vertices[1].uv1.x, 0.75, 1e-6);
    CHECK_NEAR(vertices[1].color.y, 1.0, 1e-6);
    CHECK_NEAR(vertices[1].color.w, 128.0 / 255.0, 1e-6);
}

AURORA_TEST(gltf_uses_vertex_sentinels_when_attributes_are_missing) {
    LoadedScene scene;
    std::string error;
    CHECK(load_json(triangle_asset(), scene, error) == LoadStatus::Ok);
    const aurora::asset::LoadedVertex& vertex = scene.meshes[0].primitives[0].vertices[0];
    CHECK_EQ(vertex.normal.x, 0.0f);
    CHECK_EQ(vertex.normal.y, 0.0f);
    CHECK_EQ(vertex.normal.z, 0.0f);
    CHECK_EQ(vertex.tangent.x, 0.0f);
    CHECK_EQ(vertex.tangent.w, 0.0f);
    CHECK_EQ(vertex.uv1.x, 0.0f);
    CHECK_EQ(vertex.uv1.y, 0.0f);
    CHECK_EQ(vertex.color.x, 1.0f);
    CHECK_EQ(vertex.color.y, 1.0f);
    CHECK_EQ(vertex.color.z, 1.0f);
    CHECK_EQ(vertex.color.w, 1.0f);
}

AURORA_TEST(gltf_drops_a_channel_whose_uv_set_the_primitive_lacks) {
    const std::vector<std::uint8_t> image =
        read_bytes(fixtures_dir() / "pngsuite" / "basn2c08.png");
    const std::string material =
        R"(,"materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0,"texCoord":0}},)"
        R"("normalTexture":{"index":0,"texCoord":1}}])";
    const std::string root = R"(,"textures":[{"source":0}],"images":[{"uri":")" +
                             data_uri(image, "image/png") + R"("}])";
    const std::string json = triangle_with_uv0_asset(material, root);
    LoadedScene scene;
    std::string error;
    CHECK(load_json(json, scene, error) == LoadStatus::Ok);
    CHECK_EQ(scene.materials.size(), std::size_t{2});
    if (scene.materials.size() != 2) {
        return;
    }
    CHECK(scene.materials[0].base_color_texture.has_texture);
    CHECK(scene.materials[0].normal_texture.has_texture);
    CHECK(scene.materials[1].base_color_texture.has_texture);
    CHECK(!scene.materials[1].normal_texture.has_texture);
    CHECK_EQ(scene.meshes[0].primitives[0].material, std::size_t{1});
    CHECK(warning_contains(scene, "TEXCOORD_1"));
    CHECK(warning_contains(scene, "normal texture"));
}

AURORA_TEST(gltf_degrades_a_failing_non_base_colour_texture) {
    const std::vector<std::uint8_t> image =
        read_bytes(fixtures_dir() / "pngsuite" / "basn2c08.png");
    const std::string garbage = "not a png";
    const std::vector<std::uint8_t> garbage_bytes(garbage.begin(), garbage.end());
    const std::string material =
        R"(,"materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}},)"
        R"("normalTexture":{"index":1},"emissiveTexture":{"index":2}}])";
    const std::string root = R"(,"textures":[{"source":0},{"source":1},{"source":2}],)"
                             R"("images":[{"uri":")" +
                             data_uri(image, "image/png") + R"("},{"uri":")" +
                             data_uri(garbage_bytes, "image/png") + R"("},{"uri":")" +
                             data_uri(garbage_bytes, "image/png") + R"("}])";
    const std::string json = triangle_with_uv0_asset(material, root);
    LoadedScene scene;
    std::string error;
    CHECK(load_json(json, scene, error) == LoadStatus::Ok);
    CHECK_EQ(scene.textures.size(), std::size_t{1});
    if (scene.materials.empty()) {
        return;
    }
    CHECK(scene.materials[0].base_color_texture.has_texture);
    CHECK(!scene.materials[0].normal_texture.has_texture);
    CHECK(!scene.materials[0].emissive_texture.has_texture);
    CHECK(scene.materials[0].emissive_texture.color_space ==
          aurora::asset::TextureColorSpace::Srgb);
    CHECK(warning_contains(scene, "could not be decoded"));
}

AURORA_TEST(gltf_rejects_invalid_material_fields) {
    LoadedScene scene;
    std::string error;

    const std::vector<std::uint8_t> image =
        read_bytes(fixtures_dir() / "pngsuite" / "basn2c08.png");
    const std::string texture_root = R"(,"textures":[{"source":0}],"images":[{"uri":")" +
                                     data_uri(image, "image/png") + R"("}])";
    const std::string bad_tex_coord =
        triangle_asset(R"({"POSITION":0})", R"("indices":1,"material":0)", texture_root,
                       R"(,"materials":[{"pbrMetallicRoughness":{)"
                       R"("baseColorTexture":{"index":0,"texCoord":2}}}])");
    CHECK(load_json(bad_tex_coord, scene, error) == LoadStatus::AssetError);
    CHECK(error.find("0 or 1") != std::string::npos);

    const std::string bad_metallic =
        triangle_asset(R"({"POSITION":0})", R"("indices":1,"material":0)", "",
                       R"(,"materials":[{"pbrMetallicRoughness":{"metallicFactor":2}}])");
    CHECK(load_json(bad_metallic, scene, error) == LoadStatus::AssetError);
    CHECK(error.find("outside [0, 1]") != std::string::npos);

    const std::string bad_strength =
        triangle_asset(R"({"POSITION":0})", R"("indices":1,"material":0)", texture_root,
                       R"(,"materials":[{"occlusionTexture":{"index":0,"strength":2}}])");
    CHECK(load_json(bad_strength, scene, error) == LoadStatus::AssetError);
    CHECK(error.find("outside [0, 1]") != std::string::npos);
}

AURORA_TEST(gltf_rejects_invalid_normal_and_tangent_types) {
    LoadedScene scene;
    std::string error;

    const auto attribute_asset = [](const char* attribute, const char* type,
                                    std::size_t components) {
        std::vector<std::uint8_t> buffer =
            float_bytes({0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f});
        std::vector<std::uint8_t> values(3 * components * sizeof(float), 0);
        buffer.insert(buffer.end(), values.begin(), values.end());
        const std::size_t byte_length = buffer.size();
        return std::string(R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],)"
                           R"("nodes":[{"mesh":0}],"meshes":[{"primitives":[)"
                           R"({"attributes":{"POSITION":0,")") +
               attribute + R"(":1}}]}],)" + R"("buffers":[{"uri":")" +
               data_uri(buffer, "application/octet-stream") + R"(","byteLength":)" +
               std::to_string(byte_length) + R"(}],)" +
               R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)" +
               R"({"buffer":0,"byteOffset":36,"byteLength":)" + std::to_string(byte_length - 36) +
               R"(}],)" +
               R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,)"
               R"("type":"VEC3","min":[0,0,0],"max":[1,1,0]},)" +
               R"({"bufferView":1,"componentType":5126,"count":3,"type":")" + type + R"("}]})";
    };

    CHECK(load_json(attribute_asset("NORMAL", "VEC2", 2), scene, error) == LoadStatus::AssetError);
    CHECK(error.find("NORMAL must be a VEC3 float accessor") != std::string::npos);
    CHECK(load_json(attribute_asset("TANGENT", "VEC3", 3), scene, error) == LoadStatus::AssetError);
    CHECK(error.find("TANGENT must be a VEC4 float accessor") != std::string::npos);
}
