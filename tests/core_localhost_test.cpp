#include <limits>
#include <string>
#include <vector>

#include "check.hpp"
#include "core/error.hpp"
#include "server_side/localhost_file.hpp"

using split::core::FlagFormat;
using split::core::LocalhostStore;
using split::core::ParseError;

namespace {

template <typename F>
bool ThrowsParseError(F&& f) {
    try {
        f();
    } catch (const ParseError&) {
        return true;
    }
    return false;
}

}  // namespace

SPLIT_TEST(localhost_format_from_extension) {
    CHECK(split::core::FormatFromPath("a/b/flags.json") == FlagFormat::kJson);
    CHECK(split::core::FormatFromPath("flags.yaml") == FlagFormat::kYaml);
    CHECK(split::core::FormatFromPath("flags.yml") == FlagFormat::kYaml);
    CHECK(split::core::FormatFromPath(".split") == FlagFormat::kLegacy);
    CHECK(split::core::FormatFromPath("flags") == FlagFormat::kLegacy);
}

SPLIT_TEST(localhost_legacy_drops_comments_and_invalid_lines) {
    const auto flags = split::core::ParseLegacyDefinitions(
        "# comment\n"
        "b_flag on\n"
        "a_flag off\r\n"
        "not valid line here\n"
        "bad$name on\n"
        "\n");
    CHECK_EQ(flags.size(), static_cast<std::size_t>(2));
    if (flags.size() == 2) {
        CHECK_EQ(flags[0].value("name", std::string()), std::string("a_flag"));
        CHECK_EQ(flags[1].value("name", std::string()), std::string("b_flag"));
    }
}

SPLIT_TEST(localhost_legacy_later_line_wins) {
    const auto flags = split::core::ParseLegacyDefinitions("f on\nf off\n");
    CHECK_EQ(flags.size(), static_cast<std::size_t>(1));
}

SPLIT_TEST(localhost_segment_file_requires_a_name) {
    CHECK(ThrowsParseError([] { split::core::ParseSegmentFile("{\"added\":[\"k\"]}"); }));
    CHECK(ThrowsParseError([] { split::core::ParseSegmentFile("{\"name\":\"  \",\"added\":[]}"); }));
    CHECK(ThrowsParseError([] { split::core::ParseSegmentFile("not json"); }));
    const auto s =
        split::core::ParseSegmentFile("{\"name\":\"beta\",\"added\":[\"a\",\"b\"],\"removed\":[\"c\"],\"till\":5}");
    CHECK_EQ(s.name, std::string("beta"));
    CHECK_EQ(s.added.size(), static_cast<std::size_t>(2));
    CHECK_EQ(s.removed.size(), static_cast<std::size_t>(1));
    CHECK_EQ(s.till, static_cast<std::int64_t>(5));
}

SPLIT_TEST(localhost_malformed_files_raise_parse_error) {
    CHECK(ThrowsParseError([] { split::core::ParseJsonDefinitions("{", 0); }));
    CHECK(ThrowsParseError([] { split::core::ParseYamlDefinitions("- f: [unterminated\n"); }));
}

// Found by fuzzing: invalid UTF-8 in a YAML file made nlohmann's dump() throw a type_error, which is not a
// ParseError and so escaped the parser.
SPLIT_TEST(localhost_yaml_invalid_utf8_is_a_parse_error_or_replaced) {
    CHECK(ThrowsParseError([] { split::core::ParseYamlDefinitions("- f:\n    config: \xff\n"); }));
    bool escaped = false;
    try {
        const auto flags = split::core::ParseYamlDefinitions("- f:\n    treatment: on\n    config: [\xff]\n");
        CHECK_EQ(flags.size(), static_cast<std::size_t>(1));
    } catch (...) {
        escaped = true;
    }
    CHECK(!escaped);
}

// Found by fuzzing: a stray closer inside a flow sequence used to loop forever, growing the list until
// the process ran out of memory.
SPLIT_TEST(localhost_yaml_stray_closer_in_flow_sequence_is_rejected) {
    CHECK(ThrowsParseError([] { split::core::ParseYamlDefinitions("- f: [}\n"); }));
    CHECK(ThrowsParseError([] { split::core::ParseYamlDefinitions("- f: [\"a\", }\n"); }));
    CHECK(ThrowsParseError([] { split::core::ParseYamlDefinitions("[a, b }]\n"); }));
}

// A plain scalar made of digits, `+` and `-` is a number only when the whole text is one: `1-2` is text, and it
// used to be read as 1 because std::stoll stops at the first character it cannot use.
SPLIT_TEST(localhost_yaml_scalar_that_is_not_wholly_a_number_stays_text) {
    const auto flags = split::core::ParseYamlDefinitions(
        "- f:\n    treatment: on\n    config: {range: 1-2, plus: 1+2, dash: -, whole: 12, signed: -5}\n");
    CHECK_EQ(flags.size(), static_cast<std::size_t>(1));
    if (flags.size() != 1) return;
    const auto text = flags[0]["configurations"]["on"].get<std::string>();
    const auto config = split::core::Json::parse(text);
    CHECK(config["range"] == "1-2");
    CHECK(config["plus"] == "1+2");
    CHECK(config["dash"] == "-");
    CHECK(config["whole"] == 12);
    CHECK(config["signed"] == -5);
}

// The shared localhost conformance case (yaml-file) states that an integer whitelist key never matches, so `keys:`
// keeps only the text entries. This pins that decision: a number in the list is dropped, not turned into text.
SPLIT_TEST(localhost_yaml_numeric_whitelist_keys_are_dropped) {
    const auto flags =
        split::core::ParseYamlDefinitions("- f:\n    treatment: on\n    keys: [123, abc, 456]\n    config: x\n");
    CHECK_EQ(flags.size(), static_cast<std::size_t>(1));
    if (flags.size() != 1) return;
    const std::string dumped = flags[0].dump();
    CHECK(dumped.find("\"abc\"") != std::string::npos);
    CHECK(dumped.find("\"123\"") == std::string::npos);
    CHECK(dumped.find("\"456\"") == std::string::npos);
}

SPLIT_TEST(localhost_yaml_flow_mapping_unquotes_keys) {
    const auto flags = split::core::ParseYamlDefinitions(
        "- f:\n    treatment: on\n    config: {\"color\": \"blue\", 'mode': \"on\", plain: 1}\n");
    CHECK_EQ(flags.size(), static_cast<std::size_t>(1));
    if (flags.size() != 1) return;
    const auto config = split::core::Json::parse(flags[0]["configurations"]["on"].get<std::string>());
    CHECK_EQ(config["color"], "blue");
    CHECK_EQ(config["mode"], "on");
    CHECK_EQ(config["plain"], 1);
    CHECK(!config.contains("\"color\""));
}

SPLIT_TEST(localhost_store_segment_updates) {
    LocalhostStore store;
    CHECK(!store.SegmentChangeNumber("beta"));
    store.PutSegment("beta", {"a", "b"}, 10);
    CHECK(store.SegmentContains("beta", "a"));
    CHECK(store.SegmentChangeNumber("beta") == 10);
    store.UpdateSegment("beta", {"c"}, {"a"}, 11);
    CHECK(!store.SegmentContains("beta", "a"));
    CHECK(store.SegmentContains("beta", "c"));
    CHECK(store.SegmentChangeNumber("beta") == 11);
    CHECK(!store.SegmentContains("missing", "a"));
}

SPLIT_TEST(localhost_static_files_replace_every_flag) {
    LocalhostStore store;
    split::core::ApplyStatic(store, split::core::ParseLegacyDefinitions("a on\nb on\n"));
    CHECK(store.flag("a") != nullptr);
    CHECK(store.flag("b") != nullptr);
    split::core::ApplyStatic(store, split::core::ParseLegacyDefinitions("b off\n"));
    CHECK(store.flag("a") == nullptr);
    CHECK(store.flag("b") != nullptr);
}

// A change number too large for 64 bits is the largest one on every CPU, not whatever a float cast gives.
SPLIT_TEST(localhost_huge_float_change_numbers_saturate) {
    const auto segment =
        split::core::ParseSegmentFile("{\"name\":\"beta\",\"added\":[],\"removed\":[],\"till\":2.2e24}");
    CHECK_EQ(segment.till, std::numeric_limits<std::int64_t>::max());
}
