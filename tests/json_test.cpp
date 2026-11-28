#include <cstddef>
#include <string>

#include "asset/json.hpp"
#include "harness.hpp"

using aurora::asset::JsonValue;
using aurora::asset::parse_json;

AURORA_TEST(json_parses_the_gltf_value_shapes) {
    JsonValue value;
    std::string error;
    const bool parsed =
        parse_json(R"({"asset":{"version":"2.0"},"scenes":[{"nodes":[0,1]}],"flag":true,)"
                   R"("count":42.5,"nothing":null})",
                   value, error);

    CHECK(parsed);
    CHECK_STR_EQ(error, "");
    CHECK(value.is_object());
    CHECK_EQ(value.size(), std::size_t{5});

    const JsonValue* asset = value.find("asset");
    CHECK(asset != nullptr);
    CHECK(asset != nullptr && asset->is_object());
    const JsonValue* version = asset != nullptr ? asset->find("version") : nullptr;
    CHECK(version != nullptr && version->is_string());
    CHECK(version != nullptr && version->string() == "2.0");

    const JsonValue* scenes = value.find("scenes");
    CHECK(scenes != nullptr && scenes->is_array());
    CHECK(scenes != nullptr && scenes->size() == 1);
    if (scenes != nullptr && scenes->size() == 1) {
        const JsonValue& nodes = scenes->array().front().find("nodes")->array().front();
        CHECK(nodes.is_number());
        CHECK_EQ(nodes.number(), 0.0);
    }

    CHECK(value.find("flag") != nullptr && value.find("flag")->boolean());
    CHECK(value.find("count") != nullptr && value.find("count")->number() == 42.5);
    CHECK(value.find("nothing") != nullptr && value.find("nothing")->is_null());
    CHECK(value.find("missing") == nullptr);
}

AURORA_TEST(json_decodes_string_escapes_and_surrogate_pairs) {
    JsonValue value;
    std::string error;
    const bool parsed = parse_json(R"("line\nquote\"slash\\\u20AC\uD83D\uDE00")", value, error);

    CHECK(parsed);
    CHECK(value.is_string());
    CHECK_STR_EQ(value.string(), "line\nquote\"slash\\\xE2\x82\xAC\xF0\x9F\x98\x80");
}

AURORA_TEST(json_rejects_malformed_documents_with_a_location) {
    const char* malformed[] = {
        "",   "{",  "{\"a\":1,}", "[1 2]", "\"unterminated", "\"bad\\qescape\"", "\"\\uD800\"",
        "01", "1.", "true false", "\x80",
    };

    for (const char* text : malformed) {
        JsonValue value;
        std::string error;
        CHECK(!parse_json(text, value, error));
        CHECK(!error.empty());
        CHECK(error.find("line ") != std::string::npos);
    }
}

AURORA_TEST(json_rejects_excessive_nesting) {
    std::string text(300, '[');
    text += std::string(300, ']');

    JsonValue value;
    std::string error;
    CHECK(!parse_json(text, value, error));
    CHECK(error.find("nesting") != std::string::npos);
}

AURORA_TEST(json_preserves_object_member_order) {
    JsonValue value;
    std::string error;
    CHECK(parse_json(R"({"z":1,"a":2})", value, error));
    CHECK_EQ(value.object().size(), std::size_t{2});
    CHECK_STR_EQ(value.object()[0].first, "z");
    CHECK_STR_EQ(value.object()[1].first, "a");
}
