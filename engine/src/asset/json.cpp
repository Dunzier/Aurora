#include "json.hpp"

#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <system_error>

namespace aurora::asset {
namespace {

constexpr int kMaxDepth = 256;

bool valid_utf8(std::string_view text) {
    std::size_t index = 0;
    while (index < text.size()) {
        const auto lead = static_cast<unsigned char>(text[index]);
        std::size_t continuation = 0;
        std::uint32_t code_point = 0;
        if (lead < 0x80) {
            ++index;
            continue;
        }
        if ((lead & 0xE0) == 0xC0) {
            continuation = 1;
            code_point = lead & 0x1FU;
        } else if ((lead & 0xF0) == 0xE0) {
            continuation = 2;
            code_point = lead & 0x0FU;
        } else if ((lead & 0xF8) == 0xF0) {
            continuation = 3;
            code_point = lead & 0x07U;
        } else {
            return false;
        }
        if (index + continuation >= text.size()) {
            return false;
        }
        for (std::size_t offset = 1; offset <= continuation; ++offset) {
            const auto next = static_cast<unsigned char>(text[index + offset]);
            if ((next & 0xC0) != 0x80) {
                return false;
            }
            code_point = (code_point << 6U) | (next & 0x3FU);
        }
        // Reject overlong encodings, UTF-16 surrogates, and values above the
        // Unicode maximum.
        const std::uint32_t minimum =
            continuation == 1 ? 0x80U : (continuation == 2 ? 0x800U : 0x10000U);
        if (code_point < minimum || code_point > 0x10FFFFU ||
            (code_point >= 0xD800U && code_point <= 0xDFFFU)) {
            return false;
        }
        index += continuation + 1;
    }
    return true;
}

void append_utf8(std::string& output, std::uint32_t code_point) {
    if (code_point <= 0x7FU) {
        output.push_back(static_cast<char>(code_point));
    } else if (code_point <= 0x7FFU) {
        output.push_back(static_cast<char>(0xC0U | (code_point >> 6U)));
        output.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
    } else if (code_point <= 0xFFFFU) {
        output.push_back(static_cast<char>(0xE0U | (code_point >> 12U)));
        output.push_back(static_cast<char>(0x80U | ((code_point >> 6U) & 0x3FU)));
        output.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
    } else {
        output.push_back(static_cast<char>(0xF0U | (code_point >> 18U)));
        output.push_back(static_cast<char>(0x80U | ((code_point >> 12U) & 0x3FU)));
        output.push_back(static_cast<char>(0x80U | ((code_point >> 6U) & 0x3FU)));
        output.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
    }
}

bool is_digit(char character) {
    return character >= '0' && character <= '9';
}

}  // namespace

const JsonValue* JsonValue::find(std::string_view key) const noexcept {
    if (!is_object()) {
        return nullptr;
    }
    for (const auto& [name, value] : object_) {
        if (name == key) {
            return &value;
        }
    }
    return nullptr;
}

std::size_t JsonValue::size() const noexcept {
    if (is_array()) {
        return array_.size();
    }
    if (is_object()) {
        return object_.size();
    }
    return 0;
}

// The recursive-descent parser. It records the byte offset of a failure and
// reports a line and column computed from the original text.
class JsonParser {
public:
    JsonParser(std::string_view text, std::string& error) : text_(text), error_(error) {}

    bool parse(JsonValue& value) {
        skip_whitespace();
        if (!parse_value(value, 0)) {
            return fail();
        }
        skip_whitespace();
        if (position_ != text_.size()) {
            set_error("unexpected trailing content");
            return fail();
        }
        return true;
    }

private:
    bool fail() {
        if (error_.empty()) {
            set_error("invalid JSON");
        }
        return false;
    }

    void set_error(std::string_view message) {
        if (!error_.empty()) {
            return;
        }
        std::size_t line = 1;
        std::size_t column = 1;
        for (std::size_t index = 0; index < position_ && index < text_.size(); ++index) {
            if (text_[index] == '\n') {
                ++line;
                column = 1;
            } else {
                ++column;
            }
        }
        error_ = "JSON error at line " + std::to_string(line) + ", column " +
                 std::to_string(column) + ": " + std::string(message);
    }

    void skip_whitespace() {
        while (position_ < text_.size()) {
            const char character = text_[position_];
            if (character == ' ' || character == '\t' || character == '\n' || character == '\r') {
                ++position_;
            } else {
                break;
            }
        }
    }

    bool consume(char expected) {
        if (position_ < text_.size() && text_[position_] == expected) {
            ++position_;
            return true;
        }
        return false;
    }

    bool parse_value(JsonValue& value, int depth) {
        if (depth > kMaxDepth) {
            set_error("nesting is too deep");
            return false;
        }
        if (position_ >= text_.size()) {
            set_error("unexpected end of input");
            return false;
        }
        switch (text_[position_]) {
            case '{':
                return parse_object(value, depth);
            case '[':
                return parse_array(value, depth);
            case '"':
                value.type_ = JsonValue::Type::String;
                return parse_string(value.string_);
            case 't':
                if (text_.substr(position_, 4) == "true") {
                    position_ += 4;
                    value.type_ = JsonValue::Type::Boolean;
                    value.boolean_ = true;
                    return true;
                }
                set_error("invalid literal");
                return false;
            case 'f':
                if (text_.substr(position_, 5) == "false") {
                    position_ += 5;
                    value.type_ = JsonValue::Type::Boolean;
                    value.boolean_ = false;
                    return true;
                }
                set_error("invalid literal");
                return false;
            case 'n':
                if (text_.substr(position_, 4) == "null") {
                    position_ += 4;
                    value.type_ = JsonValue::Type::Null;
                    return true;
                }
                set_error("invalid literal");
                return false;
            default:
                return parse_number(value);
        }
    }

    bool parse_number(JsonValue& value) {
        const std::size_t start = position_;
        if (position_ < text_.size() && text_[position_] == '-') {
            ++position_;
        }
        if (position_ >= text_.size()) {
            set_error("incomplete number");
            return false;
        }
        if (text_[position_] == '0') {
            ++position_;
            if (position_ < text_.size() && is_digit(text_[position_])) {
                set_error("numbers must not have leading zeros");
                return false;
            }
        } else if (text_[position_] >= '1' && text_[position_] <= '9') {
            while (position_ < text_.size() && is_digit(text_[position_])) {
                ++position_;
            }
        } else {
            set_error("expected a number");
            return false;
        }
        if (position_ < text_.size() && text_[position_] == '.') {
            ++position_;
            if (position_ >= text_.size() || !is_digit(text_[position_])) {
                set_error("fraction digits are missing");
                return false;
            }
            while (position_ < text_.size() && is_digit(text_[position_])) {
                ++position_;
            }
        }
        if (position_ < text_.size() && (text_[position_] == 'e' || text_[position_] == 'E')) {
            ++position_;
            if (position_ < text_.size() && (text_[position_] == '+' || text_[position_] == '-')) {
                ++position_;
            }
            if (position_ >= text_.size() || !is_digit(text_[position_])) {
                set_error("exponent digits are missing");
                return false;
            }
            while (position_ < text_.size() && is_digit(text_[position_])) {
                ++position_;
            }
        }

        const std::string_view token = text_.substr(start, position_ - start);
        double number = 0.0;
        const auto result = std::from_chars(token.data(), token.data() + token.size(), number,
                                            std::chars_format::general);
        if (result.ec != std::errc() || result.ptr != token.data() + token.size() ||
            !std::isfinite(number)) {
            set_error("number is outside the supported range");
            return false;
        }
        value.type_ = JsonValue::Type::Number;
        value.number_ = number;
        return true;
    }

    bool parse_hex4(std::uint32_t& value) {
        if (position_ + 4 > text_.size()) {
            set_error("incomplete Unicode escape");
            return false;
        }
        value = 0;
        for (int index = 0; index < 4; ++index) {
            const char character = text_[position_ + static_cast<std::size_t>(index)];
            std::uint32_t digit = 0;
            if (character >= '0' && character <= '9') {
                digit = static_cast<std::uint32_t>(character - '0');
            } else if (character >= 'a' && character <= 'f') {
                digit = static_cast<std::uint32_t>(character - 'a' + 10);
            } else if (character >= 'A' && character <= 'F') {
                digit = static_cast<std::uint32_t>(character - 'A' + 10);
            } else {
                set_error("invalid Unicode escape");
                return false;
            }
            value = (value << 4U) | digit;
        }
        position_ += 4;
        return true;
    }

    bool parse_string(std::string& output) {
        output.clear();
        if (!consume('"')) {
            set_error("expected a string");
            return false;
        }
        while (position_ < text_.size()) {
            const auto character = static_cast<unsigned char>(text_[position_]);
            if (character == '"') {
                ++position_;
                if (!valid_utf8(output)) {
                    set_error("string is not valid UTF-8");
                    return false;
                }
                return true;
            }
            if (character < 0x20U) {
                set_error("unescaped control character in string");
                return false;
            }
            if (character != '\\') {
                output.push_back(static_cast<char>(character));
                ++position_;
                continue;
            }

            ++position_;
            if (position_ >= text_.size()) {
                set_error("unterminated escape sequence");
                return false;
            }
            const char escape = text_[position_++];
            switch (escape) {
                case '"':
                    output.push_back('"');
                    break;
                case '\\':
                    output.push_back('\\');
                    break;
                case '/':
                    output.push_back('/');
                    break;
                case 'b':
                    output.push_back('\b');
                    break;
                case 'f':
                    output.push_back('\f');
                    break;
                case 'n':
                    output.push_back('\n');
                    break;
                case 'r':
                    output.push_back('\r');
                    break;
                case 't':
                    output.push_back('\t');
                    break;
                case 'u': {
                    std::uint32_t code_point = 0;
                    if (!parse_hex4(code_point)) {
                        return false;
                    }
                    if (code_point >= 0xD800U && code_point <= 0xDBFFU) {
                        // A high surrogate must be followed by a low surrogate.
                        if (position_ + 2 > text_.size() || text_[position_] != '\\' ||
                            text_[position_ + 1] != 'u') {
                            set_error("unpaired surrogate in Unicode escape");
                            return false;
                        }
                        position_ += 2;
                        std::uint32_t low = 0;
                        if (!parse_hex4(low)) {
                            return false;
                        }
                        if (low < 0xDC00U || low > 0xDFFFU) {
                            set_error("invalid low surrogate in Unicode escape");
                            return false;
                        }
                        code_point = 0x10000U + ((code_point - 0xD800U) << 10U) + (low - 0xDC00U);
                    } else if (code_point >= 0xDC00U && code_point <= 0xDFFFU) {
                        set_error("unpaired surrogate in Unicode escape");
                        return false;
                    }
                    append_utf8(output, code_point);
                    break;
                }
                default:
                    set_error("invalid escape sequence");
                    return false;
            }
        }
        set_error("unterminated string");
        return false;
    }

    bool parse_array(JsonValue& value, int depth) {
        consume('[');
        value.type_ = JsonValue::Type::Array;
        skip_whitespace();
        if (consume(']')) {
            return true;
        }
        while (true) {
            value.array_.emplace_back();
            if (!parse_value(value.array_.back(), depth + 1)) {
                return false;
            }
            skip_whitespace();
            if (consume(']')) {
                return true;
            }
            if (!consume(',')) {
                set_error("expected ',' or ']' in array");
                return false;
            }
            skip_whitespace();
        }
    }

    bool parse_object(JsonValue& value, int depth) {
        consume('{');
        value.type_ = JsonValue::Type::Object;
        skip_whitespace();
        if (consume('}')) {
            return true;
        }
        while (true) {
            std::string key;
            if (!parse_string(key)) {
                return false;
            }
            skip_whitespace();
            if (!consume(':')) {
                set_error("expected ':' after object key");
                return false;
            }
            skip_whitespace();
            value.object_.emplace_back(std::move(key), JsonValue{});
            if (!parse_value(value.object_.back().second, depth + 1)) {
                return false;
            }
            skip_whitespace();
            if (consume('}')) {
                return true;
            }
            if (!consume(',')) {
                set_error("expected ',' or '}' in object");
                return false;
            }
            skip_whitespace();
        }
    }

    std::string_view text_;
    std::string& error_;
    std::size_t position_ = 0;
};

bool parse_json(std::string_view text, JsonValue& value, std::string& error) {
    error.clear();
    value = JsonValue{};
    JsonParser parser(text, error);
    return parser.parse(value);
}

}  // namespace aurora::asset
