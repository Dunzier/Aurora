#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aurora::asset {

// A parsed JSON value (RFC 8259). Objects keep their members in document order
// and lookup is linear; glTF objects are small, so this keeps the parser and
// the value type simple. The type-specific accessors must only be called after
// checking type(); they return a default instead of throwing otherwise.
class JsonValue {
public:
    enum class Type {
        Null,
        Boolean,
        Number,
        String,
        Array,
        Object,
    };

    JsonValue() = default;

    [[nodiscard]] Type type() const noexcept {
        return type_;
    }
    [[nodiscard]] bool is_null() const noexcept {
        return type_ == Type::Null;
    }
    [[nodiscard]] bool is_boolean() const noexcept {
        return type_ == Type::Boolean;
    }
    [[nodiscard]] bool is_number() const noexcept {
        return type_ == Type::Number;
    }
    [[nodiscard]] bool is_string() const noexcept {
        return type_ == Type::String;
    }
    [[nodiscard]] bool is_array() const noexcept {
        return type_ == Type::Array;
    }
    [[nodiscard]] bool is_object() const noexcept {
        return type_ == Type::Object;
    }

    [[nodiscard]] bool boolean() const noexcept {
        return boolean_;
    }
    [[nodiscard]] double number() const noexcept {
        return number_;
    }
    [[nodiscard]] const std::string& string() const noexcept {
        return string_;
    }
    [[nodiscard]] const std::vector<JsonValue>& array() const noexcept {
        return array_;
    }
    [[nodiscard]] const std::vector<std::pair<std::string, JsonValue>>& object() const noexcept {
        return object_;
    }

    // The first member named `key`, or nullptr when this is not an object or
    // the key is absent.
    [[nodiscard]] const JsonValue* find(std::string_view key) const noexcept;

    // Number of array elements or object members; zero for other types.
    [[nodiscard]] std::size_t size() const noexcept;

private:
    friend class JsonParser;

    Type type_ = Type::Null;
    bool boolean_ = false;
    double number_ = 0.0;
    std::string string_;
    std::vector<JsonValue> array_;
    std::vector<std::pair<std::string, JsonValue>> object_;
};

// Parses a complete JSON text. Returns false and fills `error` with a
// line/column diagnostic when the text is not valid RFC 8259 JSON. DoS guards:
// nesting is limited, and strings must be valid UTF-8.
[[nodiscard]] bool parse_json(std::string_view text, JsonValue& value, std::string& error);

}  // namespace aurora::asset
