#include "gltf.hpp"

#include "json.hpp"
#include "quaternion.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>

namespace aurora::asset {
namespace {

constexpr std::uint32_t kGlbMagic = 0x46546C67;  // "glTF"
constexpr std::uint32_t kGlbJsonChunk = 0x4E4F534A;
constexpr std::uint32_t kGlbBinChunk = 0x004E4942;

std::uint32_t read_le32(const std::uint8_t* bytes) noexcept {
    return static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8U) |
           (static_cast<std::uint32_t>(bytes[2]) << 16U) |
           (static_cast<std::uint32_t>(bytes[3]) << 24U);
}

bool read_file(const std::filesystem::path& path, std::vector<std::uint8_t>& bytes,
               std::string& error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "cannot open '" + path.string() + "'";
        return false;
    }
    bytes.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    if (!file.good() && !file.eof()) {
        error = "cannot read '" + path.string() + "'";
        return false;
    }
    return true;
}

int hex_value(char character) {
    if (character >= '0' && character <= '9') {
        return character - '0';
    }
    if (character >= 'a' && character <= 'f') {
        return character - 'a' + 10;
    }
    if (character >= 'A' && character <= 'F') {
        return character - 'A' + 10;
    }
    return -1;
}

std::string percent_decode(std::string_view text, bool& ok) {
    ok = true;
    std::string decoded;
    decoded.reserve(text.size());
    for (std::size_t index = 0; index < text.size(); ++index) {
        if (text[index] != '%') {
            decoded.push_back(text[index]);
            continue;
        }
        if (index + 2 >= text.size()) {
            ok = false;
            return {};
        }
        const int high = hex_value(text[index + 1]);
        const int low = hex_value(text[index + 2]);
        if (high < 0 || low < 0) {
            ok = false;
            return {};
        }
        const char value = static_cast<char>((high << 4) | low);
        if (value == '\0') {
            ok = false;
            return {};
        }
        decoded.push_back(value);
        index += 2;
    }
    return decoded;
}

bool base64_decode(std::string_view text, std::vector<std::uint8_t>& output, std::string& error) {
    auto value_of = [](char character) -> int {
        if (character >= 'A' && character <= 'Z') {
            return character - 'A';
        }
        if (character >= 'a' && character <= 'z') {
            return character - 'a' + 26;
        }
        if (character >= '0' && character <= '9') {
            return character - '0' + 52;
        }
        if (character == '+') {
            return 62;
        }
        if (character == '/') {
            return 63;
        }
        return -1;
    };

    output.clear();
    std::uint32_t accumulator = 0;
    int bits = 0;
    std::size_t padding = 0;
    for (char character : text) {
        if (character == '=') {
            ++padding;
            continue;
        }
        if (padding != 0) {
            error = "base64 data has characters after its padding";
            return false;
        }
        const int value = value_of(character);
        if (value < 0) {
            error = "base64 data contains an invalid character";
            return false;
        }
        accumulator = (accumulator << 6U) | static_cast<std::uint32_t>(value);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            output.push_back(static_cast<std::uint8_t>((accumulator >> bits) & 0xFFU));
        }
    }
    if (padding > 2 || (bits != 0 && padding == 0) || (padding != 0 && (text.size() % 4) != 0)) {
        error = "base64 data has invalid padding";
        return false;
    }
    return true;
}

bool decode_data_uri(std::string_view uri, std::vector<std::uint8_t>& output, std::string& mime,
                     std::string& error) {
    if (!uri.starts_with("data:")) {
        error = "not a data URI";
        return false;
    }
    const std::size_t comma = uri.find(',');
    if (comma == std::string_view::npos) {
        error = "data URI is missing its comma";
        return false;
    }
    std::string_view header = uri.substr(5, comma - 5);
    const bool base64 = header.ends_with(";base64");
    if (!base64) {
        error = "data URI must use base64 encoding";
        return false;
    }
    header.remove_suffix(7);
    mime = std::string(header);
    return base64_decode(uri.substr(comma + 1), output, error);
}

bool has_uri_scheme(std::string_view uri) {
    if (uri.empty() || !std::isalpha(static_cast<unsigned char>(uri[0]))) {
        return false;
    }
    for (std::size_t index = 1; index < uri.size(); ++index) {
        const char character = uri[index];
        if (character == ':') {
            return true;
        }
        if (!std::isalnum(static_cast<unsigned char>(character)) && character != '+' &&
            character != '-' && character != '.') {
            return false;
        }
    }
    return false;
}

// Resolves an asset-relative URI. Network URIs, absolute paths, authority
// forms, and paths that escape the asset directory are rejected so loading is
// deterministic and offline.
bool resolve_relative_uri(std::string_view uri, const std::filesystem::path& base,
                          std::filesystem::path& path, std::string& error) {
    if (uri.empty()) {
        error = "URI is empty";
        return false;
    }
    if (has_uri_scheme(uri)) {
        error = "URI '" + std::string(uri) +
                "' uses a scheme; only relative paths and data URIs are supported";
        return false;
    }
    if (uri.front() == '/' || uri.front() == '\\' || uri.starts_with("//")) {
        error = "absolute URI '" + std::string(uri) + "' is not supported";
        return false;
    }
    if (uri.find('\\') != std::string_view::npos) {
        error = "URI '" + std::string(uri) + "' contains a backslash";
        return false;
    }
    bool decoded_ok = false;
    const std::string decoded = percent_decode(uri, decoded_ok);
    if (!decoded_ok) {
        error = "URI '" + std::string(uri) + "' has invalid percent-encoding";
        return false;
    }
    // Percent-decoding can reveal a form the raw check did not see, such as an
    // encoded drive letter, UNC share, or absolute path.
    if (decoded.empty() || decoded.front() == '/' || decoded.front() == '\\' ||
        decoded.find('\\') != std::string::npos || decoded.find(':') != std::string::npos) {
        error = "URI '" + std::string(uri) + "' resolves to an absolute or non-relative path";
        return false;
    }
    std::filesystem::path relative;
    std::size_t start = 0;
    while (start <= decoded.size()) {
        const std::size_t slash = decoded.find('/', start);
        const std::string segment =
            decoded.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        if (segment == "..") {
            error = "URI '" + std::string(uri) + "' escapes the asset directory";
            return false;
        }
        if (!segment.empty() && segment != ".") {
            relative /= std::filesystem::path(
                std::u8string(reinterpret_cast<const char8_t*>(segment.data()), segment.size()));
        }
        if (slash == std::string::npos) {
            break;
        }
        start = slash + 1;
    }
    if (relative.empty() || relative.is_absolute() || relative.has_root_name() ||
        relative.has_root_directory()) {
        error = "URI '" + std::string(uri) + "' does not name a relative file";
        return false;
    }
    path = base / relative;
    return true;
}

bool load_uri(std::string_view uri, const std::filesystem::path& base,
              std::vector<std::uint8_t>& bytes, std::string& declared_mime, std::string& error,
              bool& io_error) {
    declared_mime.clear();
    if (uri.starts_with("data:")) {
        return decode_data_uri(uri, bytes, declared_mime, error);
    }
    std::filesystem::path path;
    if (!resolve_relative_uri(uri, base, path, error)) {
        return false;
    }
    if (!read_file(path, bytes, error)) {
        io_error = true;
        return false;
    }
    return true;
}

bool component_size(int component_type, std::size_t& size) {
    switch (component_type) {
        case kComponentByte:
        case kComponentUnsignedByte:
            size = 1;
            return true;
        case kComponentShort:
        case kComponentUnsignedShort:
            size = 2;
            return true;
        case kComponentUnsignedInt:
        case kComponentFloat:
            size = 4;
            return true;
        default:
            return false;
    }
}

bool type_shape(const std::string& type, std::size_t& components, std::size_t& columns,
                std::size_t& rows) {
    if (type == "SCALAR") {
        components = 1;
        columns = 1;
        rows = 1;
        return true;
    }
    if (type == "VEC2") {
        components = 2;
        columns = 1;
        rows = 2;
        return true;
    }
    if (type == "VEC3") {
        components = 3;
        columns = 1;
        rows = 3;
        return true;
    }
    if (type == "VEC4") {
        components = 4;
        columns = 1;
        rows = 4;
        return true;
    }
    if (type == "MAT2") {
        components = 4;
        columns = 2;
        rows = 2;
        return true;
    }
    if (type == "MAT3") {
        components = 9;
        columns = 3;
        rows = 3;
        return true;
    }
    if (type == "MAT4") {
        components = 16;
        columns = 4;
        rows = 4;
        return true;
    }
    return false;
}

std::size_t element_size(const std::string& type, std::size_t component_bytes) {
    std::size_t components = 0;
    std::size_t columns = 0;
    std::size_t rows = 0;
    type_shape(type, components, columns, rows);
    if (columns == 1) {
        return components * component_bytes;
    }
    const std::size_t column_bytes = rows * component_bytes;
    const std::size_t padded = (column_bytes + 3U) & ~std::size_t{3U};
    return columns * padded;
}

std::size_t component_offset(const std::string& type, std::size_t component,
                             std::size_t component_bytes) {
    std::size_t components = 0;
    std::size_t columns = 0;
    std::size_t rows = 0;
    type_shape(type, components, columns, rows);
    if (columns == 1) {
        return component * component_bytes;
    }
    const std::size_t column = component / rows;
    const std::size_t row = component % rows;
    const std::size_t column_bytes = rows * component_bytes;
    const std::size_t padded = (column_bytes + 3U) & ~std::size_t{3U};
    return column * padded + row * component_bytes;
}

double read_component(const std::uint8_t* data, int component_type) {
    switch (component_type) {
        case kComponentByte: {
            std::int8_t value = 0;
            std::memcpy(&value, data, sizeof(value));
            return static_cast<double>(value);
        }
        case kComponentUnsignedByte:
            return static_cast<double>(data[0]);
        case kComponentShort: {
            std::int16_t value = 0;
            std::memcpy(&value, data, sizeof(value));
            return static_cast<double>(value);
        }
        case kComponentUnsignedShort: {
            std::uint16_t value = 0;
            std::memcpy(&value, data, sizeof(value));
            return static_cast<double>(value);
        }
        case kComponentUnsignedInt: {
            std::uint32_t value = 0;
            std::memcpy(&value, data, sizeof(value));
            return static_cast<double>(value);
        }
        case kComponentFloat: {
            float value = 0.0F;
            std::memcpy(&value, data, sizeof(value));
            return static_cast<double>(value);
        }
        default:
            return 0.0;
    }
}

double normalize_component(double value, int component_type, bool normalized) {
    if (!normalized) {
        return value;
    }
    switch (component_type) {
        case kComponentUnsignedByte:
            return value / 255.0;
        case kComponentUnsignedShort:
            return value / 65535.0;
        case kComponentByte:
            return std::max(value / 127.0, -1.0);
        case kComponentShort:
            return std::max(value / 32767.0, -1.0);
        default:
            return value;
    }
}

bool decompose_matrix(const std::array<double, 16>& matrix, Transform& transform,
                      std::string& error) {
    constexpr double kTolerance = 1e-4;
    if (std::abs(matrix[3]) > kTolerance || std::abs(matrix[7]) > kTolerance ||
        std::abs(matrix[11]) > kTolerance || std::abs(matrix[15] - 1.0) > kTolerance) {
        error = "matrix is not affine";
        return false;
    }
    std::array<double, 3> c0{matrix[0], matrix[1], matrix[2]};
    std::array<double, 3> c1{matrix[4], matrix[5], matrix[6]};
    std::array<double, 3> c2{matrix[8], matrix[9], matrix[10]};
    const auto length = [](const std::array<double, 3>& vector) {
        return std::sqrt(vector[0] * vector[0] + vector[1] * vector[1] + vector[2] * vector[2]);
    };
    double scale_x = length(c0);
    double scale_y = length(c1);
    const double scale_z = length(c2);
    if (scale_x < 1e-8 || scale_y < 1e-8 || scale_z < 1e-8) {
        error = "matrix has a zero scale";
        return false;
    }
    for (double& value : c0) {
        value /= scale_x;
    }
    for (double& value : c1) {
        value /= scale_y;
    }
    for (double& value : c2) {
        value /= scale_z;
    }
    const auto dot = [](const std::array<double, 3>& a, const std::array<double, 3>& b) {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    };
    const std::array<double, 3> cross_c1_c2{c1[1] * c2[2] - c1[2] * c2[1],
                                            c1[2] * c2[0] - c1[0] * c2[2],
                                            c1[0] * c2[1] - c1[1] * c2[0]};
    const double determinant = dot(c0, cross_c1_c2);
    if (std::abs(std::abs(determinant) - 1.0) > kTolerance || std::abs(dot(c0, c1)) > kTolerance ||
        std::abs(dot(c0, c2)) > kTolerance || std::abs(dot(c1, c2)) > kTolerance) {
        error = "matrix contains shear or a non-orthonormal rotation";
        return false;
    }
    // A reflection cannot be represented by a quaternion. Fold it into the
    // X scale, which is the conventional decomposition.
    if (determinant < 0.0) {
        scale_x = -scale_x;
        for (double& value : c0) {
            value = -value;
        }
    }
    const Quat rotation = quaternion_from_columns(
        Vec3{static_cast<float>(c0[0]), static_cast<float>(c0[1]), static_cast<float>(c0[2])},
        Vec3{static_cast<float>(c1[0]), static_cast<float>(c1[1]), static_cast<float>(c1[2])},
        Vec3{static_cast<float>(c2[0]), static_cast<float>(c2[1]), static_cast<float>(c2[2])});
    transform.translation = {static_cast<float>(matrix[12]), static_cast<float>(matrix[13]),
                             static_cast<float>(matrix[14])};
    transform.rotation = rotation;
    transform.scale = {static_cast<float>(scale_x), static_cast<float>(scale_y),
                       static_cast<float>(scale_z)};
    return true;
}

class Parser {
public:
    Parser(GltfAsset& asset, const std::filesystem::path& base_directory, std::string& error,
           bool& io_error)
        : asset_(asset), base_directory_(base_directory), error_(error), io_error_(io_error) {
        asset_.base_directory = base_directory;
    }

    [[nodiscard]] bool parse(std::span<const std::uint8_t> bytes);

private:
    [[nodiscard]] bool parse_asset_object(const JsonValue& root);
    [[nodiscard]] bool parse_buffers(const JsonValue& root, std::span<const std::uint8_t> binary);
    [[nodiscard]] bool parse_buffer_views(const JsonValue& root);
    [[nodiscard]] bool parse_accessors(const JsonValue& root);
    [[nodiscard]] bool parse_images(const JsonValue& root);
    [[nodiscard]] bool parse_samplers(const JsonValue& root);
    [[nodiscard]] bool parse_textures(const JsonValue& root);
    [[nodiscard]] bool parse_materials(const JsonValue& root);
    [[nodiscard]] bool parse_cameras(const JsonValue& root);
    [[nodiscard]] bool parse_meshes(const JsonValue& root);
    [[nodiscard]] bool parse_nodes(const JsonValue& root);
    [[nodiscard]] bool parse_scenes(const JsonValue& root);
    [[nodiscard]] bool validate_hierarchy();
    [[nodiscard]] bool validate_sparse_data(const AccessorData& accessor, const std::string& path);

    [[nodiscard]] bool require_object(const JsonValue& value, const std::string& path) const;
    [[nodiscard]] bool require_array(const JsonValue& value, const std::string& path) const;
    [[nodiscard]] const JsonValue* required(const JsonValue& object, const char* key,
                                            const std::string& path);
    [[nodiscard]] bool read_index(const JsonValue& value, const std::string& path,
                                  std::size_t limit, std::size_t& index);
    [[nodiscard]] bool read_count(const JsonValue& value, const std::string& path,
                                  std::size_t& count);
    [[nodiscard]] bool read_number(const JsonValue& value, const std::string& path, double& number);
    [[nodiscard]] bool read_bool(const JsonValue& object, const char* key, bool fallback,
                                 bool& value);
    [[nodiscard]] bool read_string(const JsonValue& object, const char* key,
                                   const std::string& path, std::string& value, bool required);
    [[nodiscard]] bool read_vector(const JsonValue& value, const std::string& path,
                                   std::size_t count, std::vector<double>& values);

    [[nodiscard]] bool fail(const std::string& message) {
        error_ = message;
        return false;
    }

    GltfAsset& asset_;
    std::filesystem::path base_directory_;
    std::string& error_;
    bool& io_error_;
};

bool Parser::require_object(const JsonValue& value, const std::string& path) const {
    if (!value.is_object()) {
        return const_cast<Parser*>(this)->fail(path + " must be an object");
    }
    return true;
}

bool Parser::require_array(const JsonValue& value, const std::string& path) const {
    if (!value.is_array()) {
        return const_cast<Parser*>(this)->fail(path + " must be an array");
    }
    return true;
}

const JsonValue* Parser::required(const JsonValue& object, const char* key,
                                  const std::string& path) {
    if (!object.is_object()) {
        static_cast<void>(fail(path + " must be an object"));
        return nullptr;
    }
    const JsonValue* value = object.find(key);
    if (value == nullptr) {
        static_cast<void>(fail(path + "." + key + " is required"));
    }
    return value;
}

bool Parser::read_index(const JsonValue& value, const std::string& path, std::size_t limit,
                        std::size_t& index) {
    double number = 0.0;
    if (!read_number(value, path, number)) {
        return false;
    }
    if (number < 0.0 || std::floor(number) != number ||
        number > static_cast<double>(std::numeric_limits<std::size_t>::max())) {
        return fail(path + " must be a non-negative integer");
    }
    const auto converted = static_cast<std::size_t>(number);
    if (converted >= limit) {
        return fail(path + " refers to an object that does not exist");
    }
    index = converted;
    return true;
}

bool Parser::read_count(const JsonValue& value, const std::string& path, std::size_t& count) {
    double number = 0.0;
    if (!read_number(value, path, number)) {
        return false;
    }
    if (number < 1.0 || std::floor(number) != number ||
        number > static_cast<double>(std::numeric_limits<std::size_t>::max())) {
        return fail(path + " must be a positive integer");
    }
    count = static_cast<std::size_t>(number);
    return true;
}

bool Parser::read_number(const JsonValue& value, const std::string& path, double& number) {
    if (!value.is_number()) {
        return fail(path + " must be a number");
    }
    number = value.number();
    if (!std::isfinite(number)) {
        return fail(path + " must be finite");
    }
    return true;
}

bool Parser::read_bool(const JsonValue& object, const char* key, bool fallback, bool& value) {
    value = fallback;
    const JsonValue* member = object.find(key);
    if (member == nullptr) {
        return true;
    }
    if (!member->is_boolean()) {
        return fail(std::string("'") + key + "' must be a boolean");
    }
    value = member->boolean();
    return true;
}

bool Parser::read_string(const JsonValue& object, const char* key, const std::string& path,
                         std::string& value, bool required_value) {
    const JsonValue* member = object.find(key);
    if (member == nullptr) {
        if (required_value) {
            return fail(path + "." + key + " is required");
        }
        return true;
    }
    if (!member->is_string()) {
        return fail(path + "." + key + " must be a string");
    }
    value = member->string();
    return true;
}

bool Parser::read_vector(const JsonValue& value, const std::string& path, std::size_t count,
                         std::vector<double>& values) {
    if (!value.is_array() || value.size() != count) {
        return fail(path + " must be an array of " + std::to_string(count) + " numbers");
    }
    values.clear();
    for (std::size_t index = 0; index < count; ++index) {
        double number = 0.0;
        if (!read_number(value.array()[index], path + "[" + std::to_string(index) + "]", number)) {
            return false;
        }
        values.push_back(number);
    }
    return true;
}

bool Parser::parse_asset_object(const JsonValue& root) {
    const JsonValue* asset = required(root, "asset", "glTF");
    if (asset == nullptr || !require_object(*asset, "asset")) {
        return false;
    }
    std::string version;
    if (!read_string(*asset, "version", "asset", version, true)) {
        return false;
    }
    const std::size_t dot = version.find('.');
    if (dot == std::string::npos || dot == 0 || dot + 1 >= version.size() || version.size() > 16 ||
        version.find_first_not_of("0123456789") != dot) {
        return fail("asset.version must have the form <major>.<minor>");
    }
    for (std::size_t index = 0; index < version.size(); ++index) {
        if (index != dot && !std::isdigit(static_cast<unsigned char>(version[index]))) {
            return fail("asset.version must have the form <major>.<minor>");
        }
    }
    const int major = std::stoi(version.substr(0, dot));
    if (major != 2) {
        return fail("asset.version " + version + " is not glTF 2.x");
    }
    const JsonValue* min_version = asset->find("minVersion");
    if (min_version != nullptr) {
        if (!min_version->is_string()) {
            return fail("asset.minVersion must be a string");
        }
        const std::string minimum = min_version->string();
        const std::size_t minimum_dot = minimum.find('.');
        if (minimum_dot == std::string::npos || minimum_dot == 0 ||
            minimum_dot + 1 >= minimum.size() || minimum.size() > 16 ||
            minimum.find_first_not_of("0123456789") != minimum_dot) {
            return fail("asset.minVersion must have the form <major>.<minor>");
        }
        for (std::size_t index = 0; index < minimum.size(); ++index) {
            if (index != minimum_dot && !std::isdigit(static_cast<unsigned char>(minimum[index]))) {
                return fail("asset.minVersion must have the form <major>.<minor>");
            }
        }
        const int minimum_major = std::stoi(minimum.substr(0, minimum_dot));
        const int minimum_minor = std::stoi(minimum.substr(minimum_dot + 1));
        if (minimum_major > 2 || (minimum_major == 2 && minimum_minor > 0)) {
            return fail("asset.minVersion " + minimum + " exceeds glTF 2.0");
        }
    }
    asset_.version = version;

    const JsonValue* required_extensions = root.find("extensionsRequired");
    if (required_extensions != nullptr) {
        if (!required_extensions->is_array()) {
            return fail("extensionsRequired must be an array");
        }
        if (!required_extensions->array().empty()) {
            std::string names;
            for (const JsonValue& name : required_extensions->array()) {
                if (!name.is_string()) {
                    return fail("extensionsRequired must contain strings");
                }
                if (!names.empty()) {
                    names += ", ";
                }
                names += name.string();
            }
            return fail("required glTF extensions are not supported: " + names);
        }
    }

    const JsonValue* animations = root.find("animations");
    if (animations != nullptr) {
        if (!animations->is_array()) {
            return fail("animations must be an array");
        }
        asset_.animation_count = animations->size();
        if (asset_.animation_count != 0) {
            asset_.warnings.push_back("animations are not supported and were ignored (" +
                                      std::to_string(asset_.animation_count) + ")");
        }
    }
    const JsonValue* skins = root.find("skins");
    if (skins != nullptr) {
        if (!skins->is_array()) {
            return fail("skins must be an array");
        }
        asset_.skin_count = skins->size();
        if (asset_.skin_count != 0) {
            asset_.warnings.push_back("skins are not supported and were ignored (" +
                                      std::to_string(asset_.skin_count) + ")");
        }
    }
    return true;
}

bool Parser::parse_buffers(const JsonValue& root, std::span<const std::uint8_t> binary) {
    const JsonValue* buffers = root.find("buffers");
    if (buffers == nullptr) {
        if (!binary.empty()) {
            return fail("the GLB binary chunk is present but the asset defines no buffers");
        }
        return true;
    }
    if (!require_array(*buffers, "buffers")) {
        return false;
    }
    asset_.buffers.resize(buffers->size());
    bool binary_used = false;
    for (std::size_t index = 0; index < buffers->size(); ++index) {
        const std::string path = "buffers[" + std::to_string(index) + "]";
        const JsonValue& buffer = buffers->array()[index];
        if (!require_object(buffer, path)) {
            return false;
        }
        const JsonValue* length_value = required(buffer, "byteLength", path);
        if (length_value == nullptr) {
            return false;
        }
        std::size_t byte_length = 0;
        if (!read_count(*length_value, path + ".byteLength", byte_length)) {
            return false;
        }
        const JsonValue* uri_value = buffer.find("uri");
        if (uri_value != nullptr) {
            if (!uri_value->is_string()) {
                return fail(path + ".uri must be a string");
            }
            std::vector<std::uint8_t> bytes;
            std::string mime;
            if (!load_uri(uri_value->string(), base_directory_, bytes, mime, error_, io_error_)) {
                error_ = path + ".uri: " + error_;
                return false;
            }
            if (bytes.size() < byte_length) {
                return fail(path + " declares " + std::to_string(byte_length) +
                            " bytes but its URI provides " + std::to_string(bytes.size()));
            }
            bytes.resize(byte_length);
            asset_.buffers[index] = std::move(bytes);
        } else {
            if (binary.empty()) {
                return fail(path + " has no uri and the asset has no binary chunk");
            }
            if (binary_used) {
                return fail("only the first buffer may use the GLB binary chunk");
            }
            if (index != 0) {
                return fail("the GLB binary chunk buffer must be the first buffer");
            }
            if (binary.size() < byte_length || binary.size() > byte_length + 3) {
                return fail("the GLB binary chunk length does not match buffers[0].byteLength");
            }
            asset_.buffers[index].assign(binary.begin(),
                                         binary.begin() + static_cast<std::ptrdiff_t>(byte_length));
            binary_used = true;
        }
    }
    if (!binary.empty() && !binary_used) {
        return fail("the GLB binary chunk is present but buffers[0] has a uri");
    }
    return true;
}

bool Parser::parse_buffer_views(const JsonValue& root) {
    const JsonValue* views = root.find("bufferViews");
    if (views == nullptr) {
        return true;
    }
    if (!require_array(*views, "bufferViews")) {
        return false;
    }
    asset_.buffer_views.resize(views->size());
    for (std::size_t index = 0; index < views->size(); ++index) {
        const std::string path = "bufferViews[" + std::to_string(index) + "]";
        const JsonValue& view = views->array()[index];
        if (!require_object(view, path)) {
            return false;
        }
        BufferViewData data;
        const JsonValue* buffer = required(view, "buffer", path);
        if (buffer == nullptr ||
            !read_index(*buffer, path + ".buffer", asset_.buffers.size(), data.buffer)) {
            return false;
        }
        if (const JsonValue* offset = view.find("byteOffset")) {
            double number = 0.0;
            if (!read_number(*offset, path + ".byteOffset", number) || number < 0.0 ||
                std::floor(number) != number) {
                return fail(path + ".byteOffset must be a non-negative integer");
            }
            data.byte_offset = static_cast<std::size_t>(number);
        }
        const JsonValue* length = required(view, "byteLength", path);
        if (length == nullptr) {
            return false;
        }
        if (!read_count(*length, path + ".byteLength", data.byte_length)) {
            return false;
        }
        if (data.byte_offset > asset_.buffers[data.buffer].size() ||
            data.byte_length > asset_.buffers[data.buffer].size() - data.byte_offset) {
            return fail(path + " extends past its buffer");
        }
        if (const JsonValue* stride = view.find("byteStride")) {
            double number = 0.0;
            if (!read_number(*stride, path + ".byteStride", number) || number < 4.0 ||
                number > 252.0 || std::floor(number) != number ||
                static_cast<int>(number) % 4 != 0) {
                return fail(path + ".byteStride must be a multiple of 4 between 4 and 252");
            }
            data.byte_stride = static_cast<std::size_t>(number);
        }
        asset_.buffer_views[index] = data;
    }
    return true;
}

bool Parser::validate_sparse_data(const AccessorData& accessor, const std::string& path) {
    const SparseData& sparse = accessor.sparse;
    std::size_t index_size = 0;
    if (!component_size(sparse.indices.component_type, index_size)) {
        return fail(path + ".sparse.indices.componentType is invalid");
    }
    const std::size_t index_offset =
        asset_.buffer_views[sparse.indices.buffer_view].byte_offset + sparse.indices.byte_offset;
    if (index_offset % index_size != 0) {
        return fail(path + ".sparse.indices is misaligned");
    }
    const BufferViewData& index_view = asset_.buffer_views[sparse.indices.buffer_view];
    if (sparse.indices.byte_offset > index_view.byte_length ||
        sparse.count > (index_view.byte_length - sparse.indices.byte_offset) / index_size) {
        return fail(path + ".sparse.indices extends past its bufferView");
    }
    std::size_t value_component_size = 0;
    if (!component_size(accessor.component_type, value_component_size)) {
        return fail(path + " has an invalid component type for sparse values");
    }
    const std::size_t value_offset =
        asset_.buffer_views[sparse.values.buffer_view].byte_offset + sparse.values.byte_offset;
    if (value_offset % value_component_size != 0) {
        return fail(path + ".sparse.values is misaligned");
    }
    const BufferViewData& value_view = asset_.buffer_views[sparse.values.buffer_view];
    if (sparse.values.byte_offset > value_view.byte_length ||
        sparse.count >
            (value_view.byte_length - sparse.values.byte_offset) / accessor.element_size) {
        return fail(path + ".sparse.values extends past its bufferView");
    }
    return true;
}

bool Parser::parse_accessors(const JsonValue& root) {
    const JsonValue* accessors = root.find("accessors");
    if (accessors == nullptr) {
        return true;
    }
    if (!require_array(*accessors, "accessors")) {
        return false;
    }
    asset_.accessors.resize(accessors->size());
    for (std::size_t index = 0; index < accessors->size(); ++index) {
        const std::string path = "accessors[" + std::to_string(index) + "]";
        const JsonValue& object = accessors->array()[index];
        if (!require_object(object, path)) {
            return false;
        }
        AccessorData data;
        const JsonValue* component_type = required(object, "componentType", path);
        const JsonValue* count = required(object, "count", path);
        const JsonValue* type = required(object, "type", path);
        if (component_type == nullptr || count == nullptr || type == nullptr) {
            return false;
        }
        double component_number = 0.0;
        if (!read_number(*component_type, path + ".componentType", component_number) ||
            std::floor(component_number) != component_number || component_number < 5120.0 ||
            component_number > 5126.0) {
            return fail(path + ".componentType must be a glTF component type");
        }
        data.component_type = static_cast<int>(component_number);
        std::size_t component_bytes = 0;
        if (!component_size(data.component_type, component_bytes)) {
            return fail(path + ".componentType is not a supported glTF component type");
        }
        if (count->is_number() && count->number() > 100000000.0) {
            return fail(path + ".count exceeds the accessor limit");
        }
        if (!count->is_number() || !read_count(*count, path + ".count", data.count)) {
            return false;
        }
        if (!type->is_string()) {
            return fail(path + ".type must be a string");
        }
        data.type = type->string();
        std::size_t components = 0;
        std::size_t columns = 0;
        std::size_t rows = 0;
        if (!type_shape(data.type, components, columns, rows)) {
            return fail(path + ".type is not a glTF accessor type");
        }
        data.components = components;
        data.element_size = element_size(data.type, component_bytes);
        if (data.count > 64000000U / components) {
            return fail(path + ".count is larger than the decoder supports");
        }
        data.normalized = false;
        if (const JsonValue* normalized = object.find("normalized")) {
            if (!normalized->is_boolean()) {
                return fail(path + ".normalized must be a boolean");
            }
            data.normalized = normalized->boolean();
            if (data.normalized && data.component_type != kComponentByte &&
                data.component_type != kComponentUnsignedByte &&
                data.component_type != kComponentShort &&
                data.component_type != kComponentUnsignedShort) {
                return fail(path + ".normalized is only valid for integer component types");
            }
        }
        if (const JsonValue* offset = object.find("byteOffset")) {
            double number = 0.0;
            if (!read_number(*offset, path + ".byteOffset", number) || number < 0.0 ||
                std::floor(number) != number) {
                return fail(path + ".byteOffset must be a non-negative integer");
            }
            data.byte_offset = static_cast<std::size_t>(number);
        }
        if (const JsonValue* buffer_view = object.find("bufferView")) {
            if (!read_index(*buffer_view, path + ".bufferView", asset_.buffer_views.size(),
                            data.buffer_view)) {
                return false;
            }
            data.has_buffer_view = true;
        } else if (data.byte_offset != 0) {
            return fail(path + ".byteOffset is non-zero but no bufferView is defined");
        }
        if (data.byte_offset % component_bytes != 0) {
            return fail(path + ".byteOffset is not aligned to its component size");
        }
        if (data.has_buffer_view) {
            const BufferViewData& view = asset_.buffer_views[data.buffer_view];
            if ((view.byte_offset + data.byte_offset) % component_bytes != 0) {
                return fail(path + " is not aligned to its component size");
            }
            const std::size_t stride = view.byte_stride != 0 ? view.byte_stride : data.element_size;
            if (data.byte_offset > view.byte_length) {
                return fail(path + " extends past its bufferView");
            }
            const std::size_t available = view.byte_length - data.byte_offset;
            const std::size_t last_offset = data.count > 1 ? data.count - 1 : 0;
            if (last_offset > available / stride ||
                last_offset * stride + data.element_size > available) {
                return fail(path + " extends past its bufferView");
            }
        }
        for (const char* key : {"min", "max"}) {
            const JsonValue* values = object.find(key);
            if (values == nullptr) {
                continue;
            }
            std::vector<double> read;
            if (!read_vector(*values, path + "." + key, data.components, read)) {
                return false;
            }
            if (key[0] == 'm' && key[1] == 'i') {
                data.has_min = true;
                data.min = std::move(read);
            } else {
                data.has_max = true;
                data.max = std::move(read);
            }
        }
        if (data.has_min && data.has_max) {
            for (std::size_t component = 0; component < data.components; ++component) {
                if (data.min[component] > data.max[component]) {
                    return fail(path + ".min exceeds .max");
                }
            }
        }
        if (const JsonValue* sparse = object.find("sparse")) {
            if (!require_object(*sparse, path + ".sparse")) {
                return false;
            }
            SparseData parsed;
            const JsonValue* count_value = required(*sparse, "count", path + ".sparse");
            if (count_value == nullptr) {
                return false;
            }
            if (!count_value->is_number() || count_value->number() < 1.0 ||
                std::floor(count_value->number()) != count_value->number()) {
                return fail(path + ".sparse.count must be a positive integer");
            }
            parsed.count = static_cast<std::size_t>(count_value->number());
            if (parsed.count > data.count) {
                return fail(path + ".sparse.count exceeds the accessor count");
            }
            const JsonValue* indices = required(*sparse, "indices", path + ".sparse");
            const JsonValue* values = required(*sparse, "values", path + ".sparse");
            if (indices == nullptr || values == nullptr ||
                !require_object(*indices, path + ".sparse.indices") ||
                !require_object(*values, path + ".sparse.values")) {
                return false;
            }
            const JsonValue* indices_view =
                required(*indices, "bufferView", path + ".sparse.indices");
            if (indices_view == nullptr) {
                return false;
            }
            if (!read_index(*indices_view, path + ".sparse.indices.bufferView",
                            asset_.buffer_views.size(), parsed.indices.buffer_view)) {
                return false;
            }
            const JsonValue* indices_offset = indices->find("byteOffset");
            if (indices_offset != nullptr) {
                double number = 0.0;
                if (!read_number(*indices_offset, path + ".sparse.indices.byteOffset", number) ||
                    number < 0.0 || std::floor(number) != number) {
                    return fail(path + ".sparse.indices.byteOffset must be a non-negative integer");
                }
                parsed.indices.byte_offset = static_cast<std::size_t>(number);
            }
            parsed.indices.component_type = kComponentUnsignedShort;
            if (const JsonValue* indices_type = indices->find("componentType")) {
                double number = 0.0;
                if (!read_number(*indices_type, path + ".sparse.indices.componentType", number) ||
                    std::floor(number) != number) {
                    return fail(path + ".sparse.indices.componentType must be an integer");
                }
                parsed.indices.component_type = static_cast<int>(number);
            }
            if (parsed.indices.component_type != kComponentUnsignedByte &&
                parsed.indices.component_type != kComponentUnsignedShort &&
                parsed.indices.component_type != kComponentUnsignedInt) {
                return fail(path + ".sparse.indices.componentType must be unsigned");
            }
            const JsonValue* values_view = required(*values, "bufferView", path + ".sparse.values");
            if (values_view == nullptr) {
                return false;
            }
            if (!read_index(*values_view, path + ".sparse.values.bufferView",
                            asset_.buffer_views.size(), parsed.values.buffer_view)) {
                return false;
            }
            const JsonValue* values_offset = values->find("byteOffset");
            if (values_offset != nullptr) {
                double number = 0.0;
                if (!read_number(*values_offset, path + ".sparse.values.byteOffset", number) ||
                    number < 0.0 || std::floor(number) != number) {
                    return fail(path + ".sparse.values.byteOffset must be a non-negative integer");
                }
                parsed.values.byte_offset = static_cast<std::size_t>(number);
            }
            data.has_sparse = true;
            data.sparse = parsed;
        }
        asset_.accessors[index] = std::move(data);
        if (asset_.accessors[index].has_sparse) {
            if (!validate_sparse_data(asset_.accessors[index], path)) {
                return false;
            }
        }
    }
    return true;
}

bool Parser::parse_images(const JsonValue& root) {
    const JsonValue* images = root.find("images");
    if (images == nullptr) {
        return true;
    }
    if (!require_array(*images, "images")) {
        return false;
    }
    asset_.images.resize(images->size());
    for (std::size_t index = 0; index < images->size(); ++index) {
        const std::string path = "images[" + std::to_string(index) + "]";
        const JsonValue& object = images->array()[index];
        if (!require_object(object, path)) {
            return false;
        }
        ImageData data;
        if (const JsonValue* name = object.find("name")) {
            if (!name->is_string()) {
                return fail(path + ".name must be a string");
            }
            data.name = name->string();
        }
        const JsonValue* uri = object.find("uri");
        const JsonValue* buffer_view = object.find("bufferView");
        if ((uri == nullptr) == (buffer_view == nullptr)) {
            return fail(path + " must define exactly one of uri and bufferView");
        }
        if (uri != nullptr) {
            if (!uri->is_string()) {
                return fail(path + ".uri must be a string");
            }
            data.uri = uri->string();
        } else {
            if (!read_index(*buffer_view, path + ".bufferView", asset_.buffer_views.size(),
                            data.buffer_view)) {
                return false;
            }
            data.from_buffer_view = true;
            if (!read_string(object, "mimeType", path, data.mime_type, true)) {
                return false;
            }
        }
        if (const JsonValue* mime = object.find("mimeType")) {
            if (!mime->is_string()) {
                return fail(path + ".mimeType must be a string");
            }
            if (!data.from_buffer_view) {
                data.mime_type = mime->string();
            }
            // Unsupported MIME types are kept rather than failing the asset:
            // an image used only by an ignored texture must not sink the
            // scene, and the loader degrades a used unsupported image.
        }
        asset_.images[index] = std::move(data);
    }
    return true;
}

bool Parser::parse_samplers(const JsonValue& root) {
    const JsonValue* samplers = root.find("samplers");
    if (samplers == nullptr) {
        return true;
    }
    if (!require_array(*samplers, "samplers")) {
        return false;
    }
    asset_.samplers.resize(samplers->size());
    for (std::size_t index = 0; index < samplers->size(); ++index) {
        const std::string path = "samplers[" + std::to_string(index) + "]";
        const JsonValue& object = samplers->array()[index];
        if (!require_object(object, path)) {
            return false;
        }
        SamplerData data;
        const auto read_mode = [&](const char* key, int& mode) {
            const JsonValue* value = object.find(key);
            if (value == nullptr) {
                return true;
            }
            if (!value->is_number() || std::floor(value->number()) != value->number() ||
                value->number() < 0.0 || value->number() > 1000000.0) {
                return fail(path + "." + key + " must be an integer");
            }
            mode = static_cast<int>(value->number());
            return true;
        };
        const auto read_wrap = [&](const char* key, SamplerWrap& wrap) {
            if (object.find(key) == nullptr) {
                return true;
            }
            int mode = 0;
            if (!read_mode(key, mode)) {
                return false;
            }
            switch (mode) {
                case 10497:
                    wrap = SamplerWrap::Repeat;
                    return true;
                case 33071:
                    wrap = SamplerWrap::ClampToEdge;
                    return true;
                case 33648:
                    wrap = SamplerWrap::MirroredRepeat;
                    return true;
                default:
                    return fail(path + "." + key + " is not a supported wrap mode");
            }
        };
        if (!read_wrap("wrapS", data.wrap_s) || !read_wrap("wrapT", data.wrap_t)) {
            return false;
        }
        int mag_filter = 9729;
        if (!read_mode("magFilter", mag_filter)) {
            return false;
        }
        if (mag_filter == 9728) {
            data.mag_filter = SamplerMagFilter::Nearest;
        } else if (mag_filter == 9729) {
            data.mag_filter = SamplerMagFilter::Linear;
        } else if (object.find("magFilter") != nullptr) {
            return fail(path + ".magFilter is not supported");
        }
        int min_filter = 9987;
        if (!read_mode("minFilter", min_filter)) {
            return false;
        }
        switch (min_filter) {
            case 9728:
                data.min_filter = SamplerMinFilter::Nearest;
                break;
            case 9729:
                data.min_filter = SamplerMinFilter::Linear;
                break;
            case 9984:
                data.min_filter = SamplerMinFilter::NearestMipmapNearest;
                break;
            case 9985:
                data.min_filter = SamplerMinFilter::LinearMipmapNearest;
                break;
            case 9986:
                data.min_filter = SamplerMinFilter::NearestMipmapLinear;
                break;
            case 9987:
                data.min_filter = SamplerMinFilter::LinearMipmapLinear;
                break;
            default:
                return fail(path + ".minFilter is not supported");
        }
        if (const JsonValue* name = object.find("name")) {
            if (!name->is_string()) {
                return fail(path + ".name must be a string");
            }
            data.name = name->string();
        }
        asset_.samplers[index] = std::move(data);
    }
    return true;
}

bool Parser::parse_textures(const JsonValue& root) {
    const JsonValue* textures = root.find("textures");
    if (textures == nullptr) {
        return true;
    }
    if (!require_array(*textures, "textures")) {
        return false;
    }
    asset_.textures.resize(textures->size());
    for (std::size_t index = 0; index < textures->size(); ++index) {
        const std::string path = "textures[" + std::to_string(index) + "]";
        const JsonValue& object = textures->array()[index];
        if (!require_object(object, path)) {
            return false;
        }
        TextureData data;
        if (const JsonValue* source = object.find("source")) {
            if (!read_index(*source, path + ".source", asset_.images.size(), data.source)) {
                return false;
            }
            data.has_source = true;
        }
        if (const JsonValue* sampler = object.find("sampler")) {
            if (!read_index(*sampler, path + ".sampler", asset_.samplers.size(), data.sampler)) {
                return false;
            }
            data.has_sampler = true;
        }
        if (const JsonValue* name = object.find("name")) {
            if (!name->is_string()) {
                return fail(path + ".name must be a string");
            }
            data.name = name->string();
        }
        asset_.textures[index] = std::move(data);
    }
    return true;
}

bool Parser::parse_materials(const JsonValue& root) {
    const JsonValue* materials = root.find("materials");
    if (materials == nullptr) {
        return true;
    }
    if (!require_array(*materials, "materials")) {
        return false;
    }
    asset_.materials.resize(materials->size());
    for (std::size_t index = 0; index < materials->size(); ++index) {
        const std::string path = "materials[" + std::to_string(index) + "]";
        const JsonValue& object = materials->array()[index];
        if (!require_object(object, path)) {
            return false;
        }
        MaterialData data;

        const auto parse_texture = [&](const JsonValue& texture, const std::string& texture_path,
                                       TextureReference& reference) -> bool {
            if (!require_object(texture, texture_path)) {
                return false;
            }
            const JsonValue* texture_index = required(texture, "index", texture_path);
            if (texture_index == nullptr || !read_index(*texture_index, texture_path + ".index",
                                                        asset_.textures.size(), reference.index)) {
                return false;
            }
            if (const JsonValue* tex_coord = texture.find("texCoord")) {
                const double value = tex_coord->number();
                if (!tex_coord->is_number() || value < 0.0 || value > 1.0 ||
                    std::floor(value) != value) {
                    return fail(texture_path + ".texCoord must be 0 or 1");
                }
                reference.tex_coord = static_cast<int>(value);
            }
            return true;
        };

        const auto read_unit_interval = [&](const JsonValue& value, const std::string& value_path,
                                            double& output) -> bool {
            double number = 0.0;
            if (!read_number(value, value_path, number)) {
                return false;
            }
            if (!std::isfinite(number) || number < 0.0 || number > 1.0) {
                return fail(value_path + " is outside [0, 1]");
            }
            output = number;
            return true;
        };

        if (const JsonValue* name = object.find("name")) {
            if (!name->is_string()) {
                return fail(path + ".name must be a string");
            }
            data.name = name->string();
        }
        if (const JsonValue* pbr = object.find("pbrMetallicRoughness")) {
            if (!require_object(*pbr, path + ".pbrMetallicRoughness")) {
                return false;
            }
            if (const JsonValue* factor = pbr->find("baseColorFactor")) {
                std::vector<double> values;
                if (!read_vector(*factor, path + ".pbrMetallicRoughness.baseColorFactor", 4,
                                 values)) {
                    return false;
                }
                for (std::size_t component = 0; component < 4; ++component) {
                    if (!std::isfinite(values[component]) || values[component] < 0.0 ||
                        values[component] > 1.0) {
                        return fail(path +
                                    ".pbrMetallicRoughness.baseColorFactor is outside [0, 1]");
                    }
                    data.base_color_factor[component] = values[component];
                }
            }
            if (const JsonValue* texture = pbr->find("baseColorTexture")) {
                if (!parse_texture(*texture, path + ".pbrMetallicRoughness.baseColorTexture",
                                   data.base_color_texture)) {
                    return false;
                }
                data.has_base_color_texture = true;
            }
            if (const JsonValue* factor = pbr->find("metallicFactor")) {
                if (!read_unit_interval(*factor, path + ".pbrMetallicRoughness.metallicFactor",
                                        data.metallic_factor)) {
                    return false;
                }
            }
            if (const JsonValue* factor = pbr->find("roughnessFactor")) {
                if (!read_unit_interval(*factor, path + ".pbrMetallicRoughness.roughnessFactor",
                                        data.roughness_factor)) {
                    return false;
                }
            }
            if (const JsonValue* texture = pbr->find("metallicRoughnessTexture")) {
                if (!parse_texture(*texture,
                                   path + ".pbrMetallicRoughness.metallicRoughnessTexture",
                                   data.metallic_roughness_texture)) {
                    return false;
                }
                data.has_metallic_roughness_texture = true;
            }
        }
        if (const JsonValue* normal = object.find("normalTexture")) {
            const std::string normal_path = path + ".normalTexture";
            if (!parse_texture(*normal, normal_path, data.normal_texture)) {
                return false;
            }
            data.has_normal_texture = true;
            if (const JsonValue* scale = normal->find("scale")) {
                double number = 0.0;
                if (!read_number(*scale, normal_path + ".scale", number) ||
                    !std::isfinite(number)) {
                    return fail(normal_path + ".scale must be a finite number");
                }
                data.normal_scale = number;
            }
        }
        if (const JsonValue* occlusion = object.find("occlusionTexture")) {
            const std::string occlusion_path = path + ".occlusionTexture";
            if (!parse_texture(*occlusion, occlusion_path, data.occlusion_texture)) {
                return false;
            }
            data.has_occlusion_texture = true;
            if (const JsonValue* strength = occlusion->find("strength")) {
                if (!read_unit_interval(*strength, occlusion_path + ".strength",
                                        data.occlusion_strength)) {
                    return false;
                }
            }
        }
        if (const JsonValue* emissive = object.find("emissiveFactor")) {
            std::vector<double> values;
            if (!read_vector(*emissive, path + ".emissiveFactor", 3, values)) {
                return false;
            }
            for (std::size_t component = 0; component < 3; ++component) {
                if (!std::isfinite(values[component]) || values[component] < 0.0 ||
                    values[component] > 1.0) {
                    return fail(path + ".emissiveFactor is outside [0, 1]");
                }
                data.emissive_factor[component] = values[component];
            }
        }
        if (const JsonValue* texture = object.find("emissiveTexture")) {
            if (!parse_texture(*texture, path + ".emissiveTexture", data.emissive_texture)) {
                return false;
            }
            data.has_emissive_texture = true;
        }
        if (!read_string(object, "alphaMode", path, data.alpha_mode, false)) {
            return false;
        }
        if (data.alpha_mode != "OPAQUE" && data.alpha_mode != "MASK" &&
            data.alpha_mode != "BLEND") {
            return fail(path + ".alphaMode is not a glTF alpha mode");
        }
        if (const JsonValue* cutoff = object.find("alphaCutoff")) {
            double number = 0.0;
            if (!read_number(*cutoff, path + ".alphaCutoff", number) || number < 0.0) {
                return fail(path + ".alphaCutoff must be a non-negative number");
            }
            if (data.alpha_mode == "MASK") {
                data.alpha_cutoff = number;
            }
        }
        if (!read_bool(object, "doubleSided", false, data.double_sided)) {
            return false;
        }
        asset_.materials[index] = std::move(data);
    }
    return true;
}

bool Parser::parse_cameras(const JsonValue& root) {
    const JsonValue* cameras = root.find("cameras");
    if (cameras == nullptr) {
        return true;
    }
    if (!require_array(*cameras, "cameras")) {
        return false;
    }
    asset_.cameras.resize(cameras->size());
    for (std::size_t index = 0; index < cameras->size(); ++index) {
        const std::string path = "cameras[" + std::to_string(index) + "]";
        const JsonValue& object = cameras->array()[index];
        if (!require_object(object, path)) {
            return false;
        }
        CameraData data;
        if (const JsonValue* name = object.find("name")) {
            if (!name->is_string()) {
                return fail(path + ".name must be a string");
            }
            data.name = name->string();
        }
        const JsonValue* type = required(object, "type", path);
        if (type == nullptr || !type->is_string()) {
            return fail(path + ".type must be a string");
        }
        const std::string& type_name = type->string();
        if (type_name == "perspective") {
            data.type = CameraData::Type::Perspective;
            const JsonValue* perspective = required(object, "perspective", path);
            if (perspective == nullptr || !require_object(*perspective, path + ".perspective")) {
                return false;
            }
            const JsonValue* yfov = required(*perspective, "yfov", path + ".perspective");
            const JsonValue* znear = required(*perspective, "znear", path + ".perspective");
            if (yfov == nullptr || znear == nullptr ||
                !read_number(*yfov, path + ".perspective.yfov", data.yfov) ||
                !read_number(*znear, path + ".perspective.znear", data.znear)) {
                return false;
            }
            if (data.yfov <= 0.0 || data.yfov >= 3.14159265358979323846 || data.znear <= 0.0) {
                return fail(path + ".perspective has invalid yfov or znear");
            }
            if (const JsonValue* zfar = perspective->find("zfar")) {
                if (!read_number(*zfar, path + ".perspective.zfar", data.zfar) ||
                    data.zfar <= data.znear) {
                    return fail(path + ".perspective.zfar must exceed znear");
                }
                data.has_zfar = true;
            }
            if (const JsonValue* aspect = perspective->find("aspectRatio")) {
                if (!read_number(*aspect, path + ".perspective.aspectRatio", data.aspect_ratio) ||
                    data.aspect_ratio <= 0.0) {
                    return fail(path + ".perspective.aspectRatio must be positive");
                }
                data.has_aspect_ratio = true;
            }
        } else if (type_name == "orthographic") {
            data.type = CameraData::Type::Orthographic;
            const JsonValue* orthographic = required(object, "orthographic", path);
            if (orthographic == nullptr || !require_object(*orthographic, path + ".orthographic")) {
                return false;
            }
            const JsonValue* xmag = required(*orthographic, "xmag", path + ".orthographic");
            const JsonValue* ymag = required(*orthographic, "ymag", path + ".orthographic");
            const JsonValue* znear = required(*orthographic, "znear", path + ".orthographic");
            const JsonValue* zfar = required(*orthographic, "zfar", path + ".orthographic");
            if (xmag == nullptr || ymag == nullptr || znear == nullptr || zfar == nullptr ||
                !read_number(*xmag, path + ".orthographic.xmag", data.xmag) ||
                !read_number(*ymag, path + ".orthographic.ymag", data.ymag) ||
                !read_number(*znear, path + ".orthographic.znear", data.znear) ||
                !read_number(*zfar, path + ".orthographic.zfar", data.zfar)) {
                return false;
            }
            if (data.xmag <= 0.0 || data.ymag <= 0.0 || data.znear < 0.0 ||
                data.zfar <= data.znear) {
                return fail(path + ".orthographic has invalid extents or clipping planes");
            }
            data.has_zfar = true;
        } else {
            return fail(path + ".type must be 'perspective' or 'orthographic'");
        }
        asset_.cameras[index] = std::move(data);
    }
    return true;
}

bool Parser::parse_meshes(const JsonValue& root) {
    const JsonValue* meshes = root.find("meshes");
    if (meshes == nullptr) {
        return true;
    }
    if (!require_array(*meshes, "meshes")) {
        return false;
    }
    asset_.meshes.resize(meshes->size());
    for (std::size_t mesh_index = 0; mesh_index < meshes->size(); ++mesh_index) {
        const std::string mesh_path = "meshes[" + std::to_string(mesh_index) + "]";
        const JsonValue& mesh_object = meshes->array()[mesh_index];
        if (!require_object(mesh_object, mesh_path)) {
            return false;
        }
        MeshData mesh;
        if (const JsonValue* name = mesh_object.find("name")) {
            if (!name->is_string()) {
                return fail(mesh_path + ".name must be a string");
            }
            mesh.name = name->string();
        }
        const JsonValue* primitives = required(mesh_object, "primitives", mesh_path);
        if (primitives == nullptr || !require_array(*primitives, mesh_path + ".primitives")) {
            return false;
        }
        if (primitives->array().empty()) {
            return fail(mesh_path + ".primitives must contain at least one primitive");
        }
        mesh.primitives.resize(primitives->size());
        for (std::size_t primitive_index = 0; primitive_index < primitives->size();
             ++primitive_index) {
            const std::string path =
                mesh_path + ".primitives[" + std::to_string(primitive_index) + "]";
            const JsonValue& object = primitives->array()[primitive_index];
            if (!require_object(object, path)) {
                return false;
            }
            PrimitiveData primitive;
            if (const JsonValue* mode = object.find("mode")) {
                if (!mode->is_number() || std::floor(mode->number()) != mode->number()) {
                    return fail(path + ".mode must be an integer");
                }
                primitive.mode = static_cast<int>(mode->number());
                if (primitive.mode < 0 || primitive.mode > 6) {
                    return fail(path + ".mode is not a glTF primitive mode");
                }
                if (primitive.mode != 4) {
                    asset_.warnings.push_back(path + " uses unsupported primitive mode " +
                                              std::to_string(primitive.mode) +
                                              " and will be skipped");
                }
            }
            const JsonValue* attributes = required(object, "attributes", path);
            if (attributes == nullptr || !require_object(*attributes, path + ".attributes")) {
                return false;
            }
            std::size_t vertex_count = 0;
            bool have_count = false;
            for (const auto& [name, value] : attributes->object()) {
                std::size_t accessor = 0;
                if (!read_index(value, path + ".attributes." + name, asset_.accessors.size(),
                                accessor)) {
                    return false;
                }
                if (!have_count) {
                    vertex_count = asset_.accessors[accessor].count;
                    have_count = true;
                } else if (asset_.accessors[accessor].count != vertex_count) {
                    return fail(path + " has attributes with different counts");
                }
                primitive.attributes.emplace_back(name, accessor);
            }
            const AccessorData* position = nullptr;
            for (const auto& [name, accessor] : primitive.attributes) {
                if (name == "POSITION") {
                    position = &asset_.accessors[accessor];
                    break;
                }
            }
            if (position == nullptr) {
                return fail(path + " has no POSITION attribute");
            }
            if (position->type != "VEC3" || position->component_type != kComponentFloat) {
                return fail(path + ".POSITION must be a VEC3 float accessor");
            }
            if (!position->has_min || !position->has_max) {
                return fail(path + ".POSITION accessor is missing min or max");
            }
            for (const auto& [name, accessor] : primitive.attributes) {
                const AccessorData& attribute = asset_.accessors[accessor];
                if (attribute.byte_offset % 4 != 0) {
                    return fail(path + ".attributes." + name +
                                " is not 4-byte aligned for vertex data");
                }
                if (attribute.has_buffer_view) {
                    const BufferViewData& view = asset_.buffer_views[attribute.buffer_view];
                    if ((view.byte_offset + attribute.byte_offset) % 4 != 0) {
                        return fail(path + ".attributes." + name +
                                    " is not 4-byte aligned within its bufferView");
                    }
                    if (view.byte_stride != 0 && view.byte_stride % 4 != 0) {
                        return fail(path + ".attributes." + name +
                                    " uses a byteStride that is not a multiple of 4");
                    }
                }
            }
            if (const JsonValue* indices = object.find("indices")) {
                if (!read_index(*indices, path + ".indices", asset_.accessors.size(),
                                primitive.indices)) {
                    return false;
                }
                const AccessorData& accessor = asset_.accessors[primitive.indices];
                if (accessor.type != "SCALAR" ||
                    (accessor.component_type != kComponentUnsignedByte &&
                     accessor.component_type != kComponentUnsignedShort &&
                     accessor.component_type != kComponentUnsignedInt)) {
                    return fail(path + ".indices must be an unsigned SCALAR accessor");
                }
                if (accessor.has_buffer_view &&
                    asset_.buffer_views[accessor.buffer_view].byte_stride != 0) {
                    return fail(path + ".indices must not use a strided bufferView");
                }
                if (primitive.mode == 4 && accessor.count % 3 != 0) {
                    return fail(path + ".indices count is not a multiple of 3");
                }
                primitive.has_indices = true;
            } else if (primitive.mode == 4 && vertex_count % 3 != 0) {
                return fail(path + " has a vertex count that is not a multiple of 3");
            }
            if (const JsonValue* material = object.find("material")) {
                if (!read_index(*material, path + ".material", asset_.materials.size(),
                                primitive.material)) {
                    return false;
                }
                primitive.has_material = true;
            }
            if (object.find("targets") != nullptr) {
                primitive.has_targets = true;
                asset_.warnings.push_back(path + " has morph targets that were ignored");
            }
            mesh.primitives[primitive_index] = std::move(primitive);
        }
        asset_.meshes[mesh_index] = std::move(mesh);
    }
    return true;
}

bool Parser::parse_nodes(const JsonValue& root) {
    const JsonValue* nodes = root.find("nodes");
    if (nodes == nullptr) {
        return true;
    }
    if (!require_array(*nodes, "nodes")) {
        return false;
    }
    asset_.nodes.resize(nodes->size());
    for (std::size_t index = 0; index < nodes->size(); ++index) {
        const std::string path = "nodes[" + std::to_string(index) + "]";
        const JsonValue& object = nodes->array()[index];
        if (!require_object(object, path)) {
            return false;
        }
        NodeData node;
        if (const JsonValue* name = object.find("name")) {
            if (!name->is_string()) {
                return fail(path + ".name must be a string");
            }
            node.name = name->string();
        }
        if (const JsonValue* mesh = object.find("mesh")) {
            if (!read_index(*mesh, path + ".mesh", asset_.meshes.size(), node.mesh)) {
                return false;
            }
            node.has_mesh = true;
        }
        if (const JsonValue* camera = object.find("camera")) {
            if (!read_index(*camera, path + ".camera", asset_.cameras.size(), node.camera)) {
                return false;
            }
            node.has_camera = true;
        }
        if (const JsonValue* children = object.find("children")) {
            if (!require_array(*children, path + ".children")) {
                return false;
            }
            for (std::size_t child_index = 0; child_index < children->size(); ++child_index) {
                std::size_t child = 0;
                if (!read_index(children->array()[child_index],
                                path + ".children[" + std::to_string(child_index) + "]",
                                asset_.nodes.size(), child)) {
                    return false;
                }
                if (child == index) {
                    return fail(path + " lists itself as a child");
                }
                node.children.push_back(child);
            }
        }
        const JsonValue* matrix = object.find("matrix");
        const bool has_trs = object.find("translation") != nullptr ||
                             object.find("rotation") != nullptr || object.find("scale") != nullptr;
        if (matrix != nullptr && has_trs) {
            return fail(path + " defines both a matrix and TRS properties");
        }
        if (matrix != nullptr) {
            std::vector<double> values;
            if (!read_vector(*matrix, path + ".matrix", 16, values)) {
                return false;
            }
            std::array<double, 16> array_values{};
            std::copy(values.begin(), values.end(), array_values.begin());
            Transform transform;
            std::string matrix_error;
            if (!decompose_matrix(array_values, transform, matrix_error)) {
                return fail(path + ".matrix is not decomposable: " + matrix_error);
            }
            node.local = transform;
        } else {
            if (const JsonValue* translation = object.find("translation")) {
                std::vector<double> values;
                if (!read_vector(*translation, path + ".translation", 3, values)) {
                    return false;
                }
                node.local.translation = {static_cast<float>(values[0]),
                                          static_cast<float>(values[1]),
                                          static_cast<float>(values[2])};
            }
            if (const JsonValue* rotation = object.find("rotation")) {
                std::vector<double> values;
                if (!read_vector(*rotation, path + ".rotation", 4, values)) {
                    return false;
                }
                const double length = std::sqrt(values[0] * values[0] + values[1] * values[1] +
                                                values[2] * values[2] + values[3] * values[3]);
                if (length < 1e-8) {
                    return fail(path + ".rotation is a zero quaternion");
                }
                node.local.rotation = {
                    static_cast<float>(values[0] / length), static_cast<float>(values[1] / length),
                    static_cast<float>(values[2] / length), static_cast<float>(values[3] / length)};
            }
            if (const JsonValue* scale = object.find("scale")) {
                std::vector<double> values;
                if (!read_vector(*scale, path + ".scale", 3, values)) {
                    return false;
                }
                node.local.scale = {static_cast<float>(values[0]), static_cast<float>(values[1]),
                                    static_cast<float>(values[2])};
            }
        }
        asset_.nodes[index] = std::move(node);
    }
    return true;
}

bool Parser::validate_hierarchy() {
    for (std::size_t parent = 0; parent < asset_.nodes.size(); ++parent) {
        std::vector<std::size_t> seen;
        for (std::size_t child : asset_.nodes[parent].children) {
            if (asset_.nodes[child].parent != -1) {
                return fail("nodes[" + std::to_string(child) + "] has more than one parent");
            }
            asset_.nodes[child].parent = static_cast<int>(parent);
            if (std::find(seen.begin(), seen.end(), child) != seen.end()) {
                return fail("nodes[" + std::to_string(parent) + "] lists a child twice");
            }
            seen.push_back(child);
        }
    }
    // A cycle is possible without multiple parents (for example a two-node
    // cycle); walk each node to the root and bound the walk by the node count.
    for (std::size_t start = 0; start < asset_.nodes.size(); ++start) {
        int current = static_cast<int>(start);
        for (std::size_t step = 0; step <= asset_.nodes.size(); ++step) {
            if (current < 0) {
                break;
            }
            current = asset_.nodes[static_cast<std::size_t>(current)].parent;
        }
        if (current >= 0) {
            return fail("the node hierarchy contains a cycle");
        }
    }
    return true;
}

bool Parser::parse_scenes(const JsonValue& root) {
    const JsonValue* scenes = root.find("scenes");
    if (scenes == nullptr) {
        return fail("the asset has no scenes");
    }
    if (!require_array(*scenes, "scenes")) {
        return false;
    }
    if (scenes->array().empty()) {
        return fail("the asset has no scenes");
    }
    asset_.scenes.resize(scenes->size());
    for (std::size_t index = 0; index < scenes->size(); ++index) {
        const std::string path = "scenes[" + std::to_string(index) + "]";
        const JsonValue& object = scenes->array()[index];
        if (!require_object(object, path)) {
            return false;
        }
        GltfScene scene;
        if (const JsonValue* name = object.find("name")) {
            if (!name->is_string()) {
                return fail(path + ".name must be a string");
            }
            scene.name = name->string();
        }
        if (const JsonValue* nodes = object.find("nodes")) {
            if (!require_array(*nodes, path + ".nodes")) {
                return false;
            }
            for (std::size_t node_index = 0; node_index < nodes->size(); ++node_index) {
                std::size_t node = 0;
                if (!read_index(nodes->array()[node_index],
                                path + ".nodes[" + std::to_string(node_index) + "]",
                                asset_.nodes.size(), node)) {
                    return false;
                }
                if (asset_.nodes[node].parent != -1) {
                    return fail(path + " lists nodes[" + std::to_string(node) +
                                "], which is not a root node");
                }
                scene.nodes.push_back(node);
            }
        }
        asset_.scenes[index] = std::move(scene);
    }
    if (const JsonValue* default_scene = root.find("scene")) {
        std::size_t index = 0;
        if (!read_index(*default_scene, "scene", asset_.scenes.size(), index)) {
            return false;
        }
        asset_.default_scene = index;
    } else {
        asset_.default_scene = 0;
    }
    return true;
}

bool Parser::parse(std::span<const std::uint8_t> bytes) {
    std::string json_text;
    std::span<const std::uint8_t> binary;
    if (bytes.size() >= 4 && read_le32(bytes.data()) == kGlbMagic) {
        GlbContents contents;
        if (!read_glb(bytes, contents, error_)) {
            return false;
        }
        json_text.assign(reinterpret_cast<const char*>(contents.json.data()), contents.json.size());
        binary = contents.binary;
    } else {
        json_text.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }

    JsonValue root;
    if (!parse_json(json_text, root, error_)) {
        return false;
    }
    if (!root.is_object()) {
        return fail("the glTF document must be a JSON object");
    }
    if (!parse_asset_object(root)) {
        return false;
    }
    if (!parse_buffers(root, binary)) {
        return false;
    }
    if (!parse_buffer_views(root)) {
        return false;
    }
    if (!parse_accessors(root)) {
        return false;
    }
    if (!parse_images(root)) {
        return false;
    }
    if (!parse_samplers(root)) {
        return false;
    }
    if (!parse_textures(root)) {
        return false;
    }
    if (!parse_materials(root)) {
        return false;
    }
    if (!parse_cameras(root)) {
        return false;
    }
    if (!parse_meshes(root)) {
        return false;
    }
    if (!parse_nodes(root)) {
        return false;
    }
    if (!validate_hierarchy()) {
        return false;
    }
    if (!parse_scenes(root)) {
        return false;
    }
    return true;
}

const std::uint8_t* accessor_element(const GltfAsset& asset, const AccessorData& accessor,
                                     std::size_t index) {
    const BufferViewData& view = asset.buffer_views[accessor.buffer_view];
    const std::vector<std::uint8_t>& buffer = asset.buffers[view.buffer];
    const std::size_t stride = view.byte_stride != 0 ? view.byte_stride : accessor.element_size;
    return buffer.data() + view.byte_offset + accessor.byte_offset + index * stride;
}

const std::uint8_t* sparse_element(const GltfAsset& asset, const SparseValuesData& values,
                                   std::size_t element_size_value, std::size_t index) {
    const BufferViewData& view = asset.buffer_views[values.buffer_view];
    const std::vector<std::uint8_t>& buffer = asset.buffers[view.buffer];
    return buffer.data() + view.byte_offset + values.byte_offset + index * element_size_value;
}

bool read_sparse_indices(const GltfAsset& asset, const AccessorData& accessor,
                         std::vector<std::uint32_t>& indices, std::string& error) {
    std::size_t index_size = 0;
    component_size(accessor.sparse.indices.component_type, index_size);
    const BufferViewData& view = asset.buffer_views[accessor.sparse.indices.buffer_view];
    const std::vector<std::uint8_t>& buffer = asset.buffers[view.buffer];
    const std::uint8_t* data =
        buffer.data() + view.byte_offset + accessor.sparse.indices.byte_offset;
    indices.resize(accessor.sparse.count);
    for (std::size_t index = 0; index < accessor.sparse.count; ++index) {
        indices[index] = static_cast<std::uint32_t>(
            read_component(data + index * index_size, accessor.sparse.indices.component_type));
        if (indices[index] >= accessor.count) {
            error = "a sparse index is outside the accessor";
            return false;
        }
        if (index > 0 && indices[index] <= indices[index - 1]) {
            error = "sparse indices are not strictly increasing";
            return false;
        }
    }
    return true;
}

// Reads every component of an accessor as an unnormalized double, applying
// sparse substitution. Both the float and index readers build on this so the
// base-buffer and sparse paths exist once.
bool read_accessor_raw(const GltfAsset& asset, const AccessorData& accessor,
                       std::vector<double>& values, std::string& error) {
    std::size_t component_bytes = 0;
    if (!component_size(accessor.component_type, component_bytes)) {
        error = "accessor has an unsupported component type";
        return false;
    }
    values.assign(accessor.count * accessor.components, 0.0);
    const auto read_element = [&](const std::uint8_t* data, std::size_t target) {
        for (std::size_t component = 0; component < accessor.components; ++component) {
            const std::size_t offset = component_offset(accessor.type, component, component_bytes);
            values[target * accessor.components + component] =
                read_component(data + offset, accessor.component_type);
        }
    };
    if (accessor.has_buffer_view) {
        for (std::size_t element = 0; element < accessor.count; ++element) {
            read_element(accessor_element(asset, accessor, element), element);
        }
    }
    if (accessor.has_sparse) {
        std::vector<std::uint32_t> indices;
        if (!read_sparse_indices(asset, accessor, indices, error)) {
            return false;
        }
        for (std::size_t entry = 0; entry < indices.size(); ++entry) {
            read_element(
                sparse_element(asset, accessor.sparse.values, accessor.element_size, entry),
                static_cast<std::size_t>(indices[entry]));
        }
    }
    return true;
}

}  // namespace

bool read_glb(std::span<const std::uint8_t> bytes, GlbContents& contents, std::string& error) {
    error.clear();
    contents = GlbContents{};
    if (bytes.size() < 12) {
        error = "GLB: file is shorter than its 12-byte header";
        return false;
    }
    if (read_le32(bytes.data()) != kGlbMagic) {
        error = "GLB: missing glTF magic";
        return false;
    }
    const std::uint32_t version = read_le32(bytes.data() + 4);
    if (version != 2) {
        error = "GLB: only container version 2 is supported";
        return false;
    }
    const std::uint32_t length = read_le32(bytes.data() + 8);
    if (length != bytes.size()) {
        error = "GLB: header length does not match the file size";
        return false;
    }

    std::size_t position = 12;
    bool have_json = false;
    bool have_binary = false;
    while (position < length) {
        if (length - position < 8) {
            error = "GLB: truncated chunk header";
            return false;
        }
        const std::uint32_t chunk_length = read_le32(bytes.data() + position);
        const std::uint32_t chunk_type = read_le32(bytes.data() + position + 4);
        if (chunk_length % 4 != 0) {
            error = "GLB: chunk length is not 4-byte aligned";
            return false;
        }
        if (static_cast<std::size_t>(chunk_length) > length - position - 8) {
            error = "GLB: chunk extends past the file";
            return false;
        }
        const std::span<const std::uint8_t> data = bytes.subspan(position + 8, chunk_length);
        if (!have_json) {
            if (chunk_type != kGlbJsonChunk) {
                error = "GLB: the first chunk must be JSON";
                return false;
            }
            contents.json = data;
            have_json = true;
        } else if (chunk_type == kGlbJsonChunk) {
            error = "GLB: duplicate JSON chunk";
            return false;
        } else if (chunk_type == kGlbBinChunk) {
            if (have_binary) {
                error = "GLB: duplicate BIN chunk";
                return false;
            }
            contents.binary = data;
            have_binary = true;
        }
        position += 8 + static_cast<std::size_t>(chunk_length);
    }
    if (!have_json) {
        error = "GLB: missing JSON chunk";
        return false;
    }
    return true;
}

bool parse_gltf_file(const std::filesystem::path& path, GltfAsset& asset, std::string& error,
                     bool& io_error) {
    error.clear();
    io_error = false;
    asset = GltfAsset{};
    std::vector<std::uint8_t> bytes;
    if (!read_file(path, bytes, error)) {
        io_error = true;
        return false;
    }
    return parse_gltf_bytes(bytes, path.parent_path(), asset, error, io_error);
}

bool parse_gltf_bytes(std::span<const std::uint8_t> bytes,
                      const std::filesystem::path& base_directory, GltfAsset& asset,
                      std::string& error, bool& io_error) {
    error.clear();
    io_error = false;
    asset = GltfAsset{};
    Parser parser(asset, base_directory, error, io_error);
    return parser.parse(bytes);
}

bool load_image_bytes(const GltfAsset& asset, std::size_t index, std::vector<std::uint8_t>& bytes,
                      std::string& mime_type, std::string& error) {
    error.clear();
    bytes.clear();
    mime_type.clear();
    if (index >= asset.images.size()) {
        error = "image index is out of range";
        return false;
    }
    const ImageData& image = asset.images[index];
    if (image.from_buffer_view) {
        if (image.buffer_view >= asset.buffer_views.size()) {
            error = "image refers to a missing bufferView";
            return false;
        }
        const BufferViewData& view = asset.buffer_views[image.buffer_view];
        if (view.buffer >= asset.buffers.size()) {
            error = "image bufferView refers to a missing buffer";
            return false;
        }
        const std::vector<std::uint8_t>& buffer = asset.buffers[view.buffer];
        if (view.byte_offset > buffer.size() ||
            view.byte_length > buffer.size() - view.byte_offset) {
            error = "image bufferView extends past its buffer";
            return false;
        }
        bytes.assign(buffer.begin() + static_cast<std::ptrdiff_t>(view.byte_offset),
                     buffer.begin() +
                         static_cast<std::ptrdiff_t>(view.byte_offset + view.byte_length));
        mime_type = image.mime_type;
        return true;
    }

    std::string data_uri_mime;
    bool io_error = false;
    if (!load_uri(image.uri, asset.base_directory, bytes, data_uri_mime, error, io_error)) {
        return false;
    }
    if (!image.mime_type.empty() && !data_uri_mime.empty() && image.mime_type != data_uri_mime) {
        error = "image declares MIME type '" + image.mime_type + "' but its data URI uses '" +
                data_uri_mime + "'";
        return false;
    }
    mime_type = image.mime_type.empty() ? data_uri_mime : image.mime_type;
    return true;
}

bool read_accessor_floats(const GltfAsset& asset, std::size_t index, std::vector<float>& values,
                          std::string& error) {
    error.clear();
    values.clear();
    if (index >= asset.accessors.size()) {
        error = "accessor index is out of range";
        return false;
    }
    const AccessorData& accessor = asset.accessors[index];
    std::vector<double> raw;
    if (!read_accessor_raw(asset, accessor, raw, error)) {
        return false;
    }
    values.resize(raw.size());
    for (std::size_t component = 0; component < raw.size(); ++component) {
        values[component] = static_cast<float>(
            normalize_component(raw[component], accessor.component_type, accessor.normalized));
    }
    return true;
}

bool read_accessor_indices(const GltfAsset& asset, std::size_t index,
                           std::vector<std::uint32_t>& values, std::string& error) {
    error.clear();
    values.clear();
    if (index >= asset.accessors.size()) {
        error = "accessor index is out of range";
        return false;
    }
    const AccessorData& accessor = asset.accessors[index];
    if (accessor.type != "SCALAR" || (accessor.component_type != kComponentUnsignedByte &&
                                      accessor.component_type != kComponentUnsignedShort &&
                                      accessor.component_type != kComponentUnsignedInt)) {
        error = "index accessor must be an unsigned SCALAR";
        return false;
    }
    std::vector<double> raw;
    if (!read_accessor_raw(asset, accessor, raw, error)) {
        return false;
    }
    values.resize(raw.size());
    for (std::size_t element = 0; element < raw.size(); ++element) {
        values[element] = static_cast<std::uint32_t>(raw[element]);
    }
    return true;
}

}  // namespace aurora::asset
