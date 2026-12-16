// JSON output and field readers, and UTF-8 decoding: the code every definition, cache file and request
// body goes through, including on a device where the bytes are not always valid.
#include <cstdint>
#include <functional>
#include <limits>
#include <string>

#include "check.hpp"
#include "core/error.hpp"
#include "core/json.hpp"
#include "core/unicode.hpp"

using namespace split::core;

namespace {

bool Throws(const std::function<void()>& call) {
    try {
        call();
    } catch (const ParseError&) {
        return true;
    }
    return false;
}

std::vector<char32_t> Decode(const std::string& bytes) { return DecodeUtf8(bytes); }

}  // namespace

SPLIT_TEST(json_dumps_matches_python_json_dumps) {
    CHECK_EQ(JsonDumps(Json(nullptr)), std::string("null"));
    CHECK_EQ(JsonDumps(Json(true)), std::string("true"));
    CHECK_EQ(JsonDumps(Json(false)), std::string("false"));
    CHECK_EQ(JsonDumps(Json(-7)), std::string("-7"));
    CHECK_EQ(JsonDumps(Json(std::uint64_t{18446744073709551615ULL})), std::string("18446744073709551615"));
    CHECK_EQ(JsonDumps(Json(1.5)), std::string("1.5"));
    CHECK_EQ(JsonDumps(Json(1.0)), std::string("1.0"));
    CHECK_EQ(JsonDumps(Json::array({1, "a", nullptr})), std::string("[1, \"a\", null]"));
    CHECK_EQ(JsonDumps(Json::array()), std::string("[]"));
    CHECK_EQ(JsonDumps(Json::object()), std::string("{}"));
    CHECK_EQ(JsonDumps(Json{{"b", 1}, {"a", Json::array({true})}}), std::string("{\"a\": [true], \"b\": 1}"));
    // A binary value has no JSON form; it is written as null rather than failing.
    CHECK_EQ(JsonDumps(Json::binary({1, 2})), std::string("null"));
}

SPLIT_TEST(json_dumps_escapes_strings_like_python) {
    CHECK_EQ(JsonDumps(Json("q\"b\\s\n\r\t\b\f")), std::string("\"q\\\"b\\\\s\\n\\r\\t\\b\\f\""));
    CHECK_EQ(JsonDumps(Json(std::string("\x01\x1f\x7f"))), std::string("\"\\u0001\\u001f\\u007f\""));
    // Non-ASCII becomes \uXXXX; a character outside the BMP becomes a surrogate pair.
    CHECK_EQ(JsonDumps(Json("caf\xc3\xa9")), std::string("\"caf\\u00e9\""));
    CHECK_EQ(JsonDumps(Json("\xf0\x9f\x98\x80")), std::string("\"\\ud83d\\ude00\""));
    // Invalid UTF-8 is written as U+FFFD instead of throwing.
    CHECK_EQ(JsonDumps(Json(std::string("a\xff"
                                        "b"))),
             std::string("\"a\\ufffdb\""));
    CHECK_EQ(JsonDumps(Json{{"k\xc3\xa9", 1}}), std::string("{\"k\\u00e9\": 1}"));
}

SPLIT_TEST(json_fields_follow_serde_rules) {
    const Json object{{"s", "x"},          {"i", 5}, {"f", 1.5}, {"b", true}, {"n", nullptr}, {"o", Json::object()},
                      {"a", Json::array()}};
    CHECK_EQ(field::Required(object, "s").get<std::string>(), std::string("x"));
    CHECK(Throws([&] { field::Required(object, "missing"); }));
    CHECK(Throws([&] { field::Required(object, "n"); }));
    CHECK(field::Optional(object, "n") == nullptr);
    CHECK(field::Optional(object, "missing") == nullptr);
    CHECK(Throws([&] { field::Optional(Json::array(), "s"); }));

    CHECK_EQ(field::AsString(object["s"], "s"), std::string("x"));
    CHECK(Throws([&] { field::AsString(object["i"], "i"); }));
    CHECK_EQ(field::AsI64(object["i"], "i"), std::int64_t{5});
    CHECK(Throws([&] { field::AsI64(object["f"], "f"); }));
    CHECK(Throws([&] { field::AsI64(object["s"], "s"); }));
    CHECK_EQ(field::AsI64(Json(std::uint64_t{9223372036854775807ULL}), "u"), std::numeric_limits<std::int64_t>::max());
    CHECK(Throws([&] { field::AsI64(Json(std::uint64_t{9223372036854775808ULL}), "u"); }));
    CHECK_EQ(field::AsF64(object["f"], "f"), 1.5);
    CHECK_EQ(field::AsF64(object["i"], "i"), 5.0);
    CHECK(Throws([&] { field::AsF64(object["s"], "s"); }));
    CHECK(field::AsBool(object["b"], "b"));
    CHECK(Throws([&] { field::AsBool(object["i"], "i"); }));
    CHECK(!Throws([&] { field::RequireObject(object["o"], "o"); }));
    CHECK(Throws([&] { field::RequireObject(object["a"], "a"); }));
    CHECK(!Throws([&] { field::RequireArray(object["a"], "a"); }));
    CHECK(Throws([&] { field::RequireArray(object["o"], "o"); }));
}

SPLIT_TEST(json_optional_fields_are_nullopt_when_missing_or_null) {
    const Json object{{"s", "x"}, {"i", 5}, {"f", 1.5}, {"b", false}, {"n", nullptr}};
    CHECK_EQ(*field::OptionalString(object, "s"), std::string("x"));
    CHECK(!field::OptionalString(object, "n"));
    CHECK(!field::OptionalString(object, "missing"));
    CHECK(Throws([&] { field::OptionalString(object, "i"); }));
    CHECK_EQ(*field::OptionalI64(object, "i"), std::int64_t{5});
    CHECK(!field::OptionalI64(object, "missing"));
    CHECK(Throws([&] { field::OptionalI64(object, "f"); }));
    CHECK_EQ(*field::OptionalF64(object, "f"), 1.5);
    CHECK(!field::OptionalF64(object, "n"));
    CHECK(Throws([&] { field::OptionalF64(object, "s"); }));
    CHECK_EQ(*field::OptionalBool(object, "b"), false);
    CHECK(!field::OptionalBool(object, "missing"));
    CHECK(Throws([&] { field::OptionalBool(object, "i"); }));
}

SPLIT_TEST(unicode_decodes_valid_utf8_of_every_length) {
    CHECK(Decode("A\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80") == (std::vector<char32_t>{0x41, 0xE9, 0x20AC, 0x1F600}));
    CHECK(Decode("").empty());
}

SPLIT_TEST(unicode_replaces_malformed_utf8_and_resumes_at_the_next_byte) {
    const char32_t bad = 0xFFFD;
    // A continuation byte with no lead, and a lead byte that cannot start a sequence.
    CHECK(Decode("\x80") == (std::vector<char32_t>{bad}));
    CHECK(Decode("\xf8z") == (std::vector<char32_t>{bad, 'z'}));
    CHECK(Decode("\xff") == (std::vector<char32_t>{bad}));
    // Truncated sequences at the end.
    CHECK(Decode("\xc3") == (std::vector<char32_t>{bad}));
    CHECK(Decode("\xe2\x82") == (std::vector<char32_t>{bad, bad}));
    CHECK(Decode("\xf0\x9f\x98") == (std::vector<char32_t>{bad, bad, bad}));
    // A bad continuation byte: the lead is replaced and the next byte is read on its own.
    CHECK(Decode("\xe2\x41\x42") == (std::vector<char32_t>{bad, 'A', 'B'}));
    CHECK(Decode("\xe2\x82\x41") == (std::vector<char32_t>{bad, bad, 'A'}));
    // Overlong encodings, surrogates and values past U+10FFFF.
    CHECK(Decode("\xc0\x80") == (std::vector<char32_t>{bad, bad}));
    CHECK(Decode("\xe0\x80\x80") == (std::vector<char32_t>{bad, bad, bad}));
    CHECK(Decode("\xed\xa0\x80") == (std::vector<char32_t>{bad, bad, bad}));
    CHECK(Decode("\xf4\x90\x80\x80") == (std::vector<char32_t>{bad, bad, bad, bad}));
}

SPLIT_TEST(unicode_encodes_every_length_and_round_trips) {
    std::string out;
    for (char32_t cp : {char32_t{0x41}, char32_t{0x7FF}, char32_t{0xE9}, char32_t{0x800}, char32_t{0xFFFF},
                        char32_t{0x10000}, char32_t{0x10FFFF}}) {
        AppendUtf8(out, cp);
    }
    CHECK_EQ(out.size(), std::size_t{1 + 2 + 2 + 3 + 3 + 4 + 4});
    CHECK(Decode(out) == (std::vector<char32_t>{0x41, 0x7FF, 0xE9, 0x800, 0xFFFF, 0x10000, 0x10FFFF}));
}

SPLIT_TEST(unicode_classifies_whitespace_and_numbers) {
    for (char32_t cp : {char32_t{0x09}, char32_t{0x0D}, char32_t{0x20}, char32_t{0x85}, char32_t{0xA0},
                        char32_t{0x1680}, char32_t{0x2000}, char32_t{0x200A}, char32_t{0x2028}, char32_t{0x2029},
                        char32_t{0x202F}, char32_t{0x205F}, char32_t{0x3000}}) {
        CHECK(IsWhitespace(cp));
    }
    for (char32_t cp : {char32_t{'a'}, char32_t{0x200B}, char32_t{0x1F}, char32_t{0x2FFF}}) {
        CHECK(!IsWhitespace(cp));
    }
    CHECK(IsNumeric(U'5'));
    CHECK(IsNumeric(0x663));
    CHECK(IsNumeric(0xB2));
    CHECK(IsNumeric(0x4E00));
    CHECK(!IsNumeric(0x11DE0));  // Unicode 17-only; the generated tables are pinned to Unicode 16.
    CHECK_EQ(std::string(UnicodeVersion()), std::string("16.0.0"));
    CHECK(!IsNumeric(U'a'));
    CHECK(!IsNumeric(0x10FFFF));
    CHECK_EQ(DecimalDigitValue(U'7'), 7);
    CHECK_EQ(DecimalDigitValue(0x663), 3);
    CHECK_EQ(DecimalDigitValue(0xFF19), 9);
    CHECK_EQ(DecimalDigitValue(0xB2), -1);
    CHECK_EQ(DecimalDigitValue(U'a'), -1);
    CHECK_EQ(DecimalDigitValue(0x10FFFF), -1);
}

SPLIT_TEST(json_dumps_escapes_like_python_with_ensure_ascii) {
    using split::core::Json;
    using split::core::JsonDumps;
    CHECK_EQ(JsonDumps(Json(" ~az09")), std::string("\" ~az09\""));
    CHECK_EQ(JsonDumps(Json(std::string("\x1f", 1))), std::string("\"\\u001f\""));
    CHECK_EQ(JsonDumps(Json("\x7f")), std::string("\"\\u007f\""));
    CHECK_EQ(JsonDumps(Json("\b\f\n\r\t\"\\")), std::string("\"\\b\\f\\n\\r\\t\\\"\\\\\""));
    CHECK_EQ(JsonDumps(Json("\xc3\xa9")), std::string("\"\\u00e9\""));
    CHECK_EQ(JsonDumps(Json("\xef\xbf\xbf")), std::string("\"\\uffff\""));
    // a code point above the BMP is written as a surrogate pair, from U+10000 up
    CHECK_EQ(JsonDumps(Json("\xf0\x90\x80\x80")), std::string("\"\\ud800\\udc00\""));
    CHECK_EQ(JsonDumps(Json("\xf0\x9f\x98\x80")), std::string("\"\\ud83d\\ude00\""));
}
