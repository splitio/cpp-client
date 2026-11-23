#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "check.hpp"
#include "core/error.hpp"
#include "core/labels.hpp"
#include "core/model.hpp"

// Parsing of feature flags and rule-based segments. The whole document is validated before any condition is
// compiled, so a flag with an unsupported matcher (which stops compilation at that condition) is still rejected
// when anything after it is malformed, as the Python SDK does.

namespace {

using split::core::Flag;
using split::core::Json;
using split::core::ParseError;
using split::core::ParseOptions;
using split::core::RuleBasedSegment;

Json Matcher(const std::string& type = "ALL_KEYS") { return Json{{"matcherType", type}, {"negate", false}}; }

Json Condition(const std::string& matcher_type = "ALL_KEYS") {
    return Json{{"conditionType", "ROLLOUT"},
                {"label", "in"},
                {"matcherGroup", {{"combiner", "AND"}, {"matchers", Json::array({Matcher(matcher_type)})}}},
                {"partitions", Json::array({Json{{"treatment", "on"}, {"size", 100}}})}};
}

Json ValidFlag() {
    return Json{{"name", "f"},
                {"seed", 1},
                {"killed", false},
                {"defaultTreatment", "off"},
                {"trafficTypeName", "user"},
                {"status", "ACTIVE"},
                {"changeNumber", 7},
                {"conditions", Json::array({Condition()})}};
}

Json ValidSegment() {
    return Json{{"name", "s"},
                {"trafficTypeName", "user"},
                {"changeNumber", 9},
                {"status", "ACTIVE"},
                {"conditions", Json::array({Condition()})}};
}

// The message of the ParseError a flag raises, or "parsed" when it was accepted.
std::string FlagError(const Json& raw, const ParseOptions& options = {}) {
    try {
        Flag::FromJson(raw, options);
    } catch (const ParseError& e) {
        return e.what();
    }
    return "parsed";
}

std::string SegmentError(const Json& raw, const ParseOptions& options = {}) {
    try {
        RuleBasedSegment::FromJson(raw, options);
    } catch (const ParseError& e) {
        return e.what();
    }
    return "parsed";
}

// Options that accept only ALL_KEYS, so a WHITELIST matcher is "unsupported" and stops compilation.
ParseOptions OnlyAllKeys() {
    ParseOptions options;
    options.flag_matchers = split::core::StringSet{"ALL_KEYS"};
    options.rule_based_segment_matchers = split::core::StringSet{"ALL_KEYS"};
    return options;
}

std::string TypeMessage(const std::string& field, const std::string& want) {
    return "invalid type for " + field + ": expected " + want;
}

struct Defect {
    const char* what;
    // Applies the defect to a condition whose matcher is unsupported (so compilation would never reach it).
    void (*apply)(Json& condition);
    std::string message;
};

std::vector<Defect> ConditionDefects() {
    return {
        {"matcherGroup is not an object", [](Json& c) { c["matcherGroup"] = 5; },
         TypeMessage("matcherGroup", "an object")},
        {"combiner is missing", [](Json& c) { c["matcherGroup"].erase("combiner"); }, "missing field combiner"},
        {"combiner is not a string", [](Json& c) { c["matcherGroup"]["combiner"] = 5; },
         TypeMessage("combiner", "a string")},
        {"matchers is not an array", [](Json& c) { c["matcherGroup"]["matchers"] = Json::object(); },
         TypeMessage("matchers", "an array")},
        {"conditionType is not a string", [](Json& c) { c["conditionType"] = 5; },
         TypeMessage("conditionType", "a string")},
        {"label is not a string", [](Json& c) { c["label"] = 5; }, TypeMessage("label", "a string")},
        {"partitions is not an array", [](Json& c) { c["partitions"] = 5; }, TypeMessage("partitions", "an array")},
        {"a partition has no treatment", [](Json& c) { c["partitions"][0].erase("treatment"); },
         "missing field treatment"},
        {"a partition treatment is not a string", [](Json& c) { c["partitions"][0]["treatment"] = 5; },
         TypeMessage("treatment", "a string")},
        {"a partition has no size", [](Json& c) { c["partitions"][0].erase("size"); }, "missing field size"},
        {"a partition size is not a number", [](Json& c) { c["partitions"][0]["size"] = "100"; },
         TypeMessage("size", "a number")},
    };
}

}  // namespace

SPLIT_TEST(model_a_valid_flag_and_segment_parse) {
    CHECK_EQ(FlagError(ValidFlag()), "parsed");
    CHECK_EQ(SegmentError(ValidSegment()), "parsed");
    const Flag f = Flag::FromJson(ValidFlag());
    CHECK_EQ(f.name, "f");
    CHECK_EQ(f.seed, 1);
    CHECK_EQ(f.default_treatment, "off");
    CHECK_EQ(f.traffic_type_name, "user");
    CHECK_EQ(f.change_number, 7);
    CHECK(f.status == split::core::Status::kActive);
    CHECK_EQ(f.conditions.size(), std::size_t(1));
    CHECK_EQ(f.conditions[0].partitions.size(), std::size_t(1));
    CHECK(f.conditions[0].label == std::optional<std::string>("in"));
    CHECK(!f.unsupported_matcher);
}

// A defect after an unsupported matcher is not seen by compilation, only by the validation pass.
SPLIT_TEST(model_validates_the_whole_flag_even_when_a_matcher_is_unsupported) {
    for (const auto& defect : ConditionDefects()) {
        Json raw = ValidFlag();
        Json bad = Condition("WHITELIST");
        defect.apply(bad);
        raw["conditions"] = Json::array({bad});
        CHECK_EQ(FlagError(raw, OnlyAllKeys()), defect.message);
        CHECK_EQ(FlagError(raw), defect.message);  // and the same without a restriction
        Json segment = ValidSegment();
        segment["conditions"] = Json::array({bad});
        CHECK_EQ(SegmentError(segment, OnlyAllKeys()), defect.message);
    }
}

SPLIT_TEST(model_validates_conditions_after_the_one_with_an_unsupported_matcher) {
    Json raw = ValidFlag();
    raw["conditions"] = Json::array({Condition("WHITELIST"), 5});
    CHECK_EQ(FlagError(raw, OnlyAllKeys()), TypeMessage("condition", "an object"));
    raw["conditions"] = Json::array({Condition("WHITELIST"), Json::object()});
    CHECK_EQ(FlagError(raw, OnlyAllKeys()), "missing field matcherGroup");
    raw["conditions"] = Json::object();
    CHECK_EQ(FlagError(raw, OnlyAllKeys()), TypeMessage("conditions", "an array"));
    raw.erase("conditions");
    CHECK_EQ(FlagError(raw), "missing field conditions");
}

SPLIT_TEST(model_a_bad_matcher_is_rejected_even_when_it_is_unsupported) {
    Json raw = ValidFlag();
    Json bad = Condition("WHITELIST");
    bad["matcherGroup"]["matchers"] = Json::array({Matcher("WHITELIST"), Json::array()});
    raw["conditions"] = Json::array({bad});
    CHECK_EQ(FlagError(raw, OnlyAllKeys()), TypeMessage("matcher", "an object"));
}

SPLIT_TEST(model_flag_must_be_an_object_and_names_the_field_that_is_wrong) {
    CHECK_EQ(FlagError(Json::array()), TypeMessage("flag", "an object"));
    CHECK_EQ(FlagError(Json(5)), TypeMessage("flag", "an object"));
    for (const char* name :
         {"name", "seed", "killed", "defaultTreatment", "trafficTypeName", "status", "changeNumber"}) {
        Json raw = ValidFlag();
        raw.erase(name);
        CHECK_EQ(FlagError(raw), std::string("missing field ") + name);
    }
}

SPLIT_TEST(model_flag_optional_collections_must_have_the_right_shape) {
    Json raw = ValidFlag();
    raw["configurations"] = 5;
    CHECK_EQ(FlagError(raw), TypeMessage("configurations", "an object"));
    raw["configurations"] = Json{{"on", 5}};
    CHECK_EQ(FlagError(raw), TypeMessage("configurations", "a string"));
    raw = ValidFlag();
    raw["sets"] = "a";
    CHECK_EQ(FlagError(raw), TypeMessage("sets", "an array"));
    raw["sets"] = Json::array({"a", 5});
    CHECK_EQ(FlagError(raw), TypeMessage("sets", "a string"));
    raw = ValidFlag();
    raw["prerequisites"] = 5;
    CHECK_EQ(FlagError(raw), TypeMessage("prerequisites", "an array"));
    raw["prerequisites"] = Json::array({Json{{"n", "other"}, {"ts", "on"}}});
    CHECK_EQ(FlagError(raw), TypeMessage("ts", "an array"));
}

SPLIT_TEST(model_flag_reads_its_optional_fields) {
    Json raw = ValidFlag();
    raw["configurations"] = Json{{"on", "{\"a\":1}"}, {"off", nullptr}};
    raw["sets"] = Json::array({"s1", "s2"});
    raw["impressionsDisabled"] = true;
    raw["prerequisites"] = Json::array({Json{{"n", "other"}, {"ts", Json::array({"on", "v2"})}}});
    raw["trafficAllocation"] = 40;
    raw["trafficAllocationSeed"] = 12;
    raw["algo"] = 2;
    const Flag f = Flag::FromJson(raw);
    CHECK_EQ(f.configurations.size(), std::size_t(2));
    CHECK(*f.ConfigFor("on") != std::nullopt);
    CHECK(*f.ConfigFor("off") == std::nullopt);
    CHECK(f.ConfigFor("missing") == nullptr);
    CHECK_EQ(f.sets.size(), std::size_t(2));
    CHECK(f.sets.count("s2") == 1);
    CHECK(f.impressions_disabled);
    CHECK_EQ(f.prerequisites.size(), std::size_t(1));
    CHECK_EQ(f.prerequisites[0].flag, "other");
    CHECK_EQ(f.prerequisites[0].treatments.size(), std::size_t(2));
    CHECK_EQ(f.traffic_allocation, 40.0);
    CHECK(f.traffic_allocation_seed == std::optional<std::int64_t>(12));
    CHECK(Flag::FromJson(ValidFlag()).impressions_disabled == false);
    raw["impressionsDisabled"] = "yes";
    CHECK_EQ(FlagError(raw), TypeMessage("impressionsDisabled", "a boolean"));
}

SPLIT_TEST(model_traffic_allocation_outside_zero_to_one_hundred_means_one_hundred) {
    for (const auto& [given, want] : std::vector<std::pair<double, double>>{
             {0, 0}, {1, 1}, {99.5, 99.5}, {100, 100}, {-1, 100}, {100.5, 100}, {1000, 100}}) {
        Json raw = ValidFlag();
        raw["trafficAllocation"] = given;
        CHECK_EQ(Flag::FromJson(raw).traffic_allocation, want);
    }
    CHECK_EQ(Flag::FromJson(ValidFlag()).traffic_allocation, 100.0);
}

SPLIT_TEST(model_partition_sizes_are_between_zero_and_one_hundred) {
    for (const double ok : {0.0, 0.5, 50.0, 100.0}) {
        Json raw = ValidFlag();
        raw["conditions"][0]["partitions"][0]["size"] = ok;
        CHECK_EQ(FlagError(raw), "parsed");
    }
    for (const double bad : {-0.5, -1.0, 100.5, 101.0, 1000.0}) {
        Json raw = ValidFlag();
        raw["conditions"][0]["partitions"][0]["size"] = bad;
        CHECK_EQ(FlagError(raw), "partition size must be between 0 and 100");
    }
}

SPLIT_TEST(model_combiner_and_condition_type_are_checked_when_compiled) {
    Json raw = ValidFlag();
    raw["conditions"][0]["matcherGroup"]["combiner"] = "OR";
    CHECK_EQ(FlagError(raw), "invalid combiner OR");
    raw = ValidFlag();
    raw["conditions"][0]["conditionType"] = "SOMETIMES";
    CHECK_EQ(FlagError(raw), "invalid conditionType SOMETIMES");
    raw["conditions"][0]["conditionType"] = "WHITELIST";
    CHECK(Flag::FromJson(raw).conditions[0].condition_type == split::core::ConditionType::kWhitelist);
    raw["conditions"][0].erase("conditionType");
    CHECK(Flag::FromJson(raw).conditions[0].condition_type == split::core::ConditionType::kWhitelist);
    raw["conditions"][0]["conditionType"] = "ROLLOUT";
    CHECK(Flag::FromJson(raw).conditions[0].condition_type == split::core::ConditionType::kRollout);
    raw["conditions"][0].erase("label");
    CHECK(!Flag::FromJson(raw).conditions[0].label.has_value());
}

SPLIT_TEST(model_only_accepted_matcher_types_are_compiled) {
    Json raw = ValidFlag();
    CHECK(!Flag::FromJson(raw, OnlyAllKeys()).unsupported_matcher);
    CHECK_EQ(Flag::FromJson(raw, OnlyAllKeys()).conditions[0].matchers.size(), std::size_t(1));
    // Without a restriction every matcher type this SDK implements is accepted.
    Json whitelist = Condition("WHITELIST");
    whitelist["matcherGroup"]["matchers"][0]["whitelistMatcherData"] = Json{{"whitelist", Json::array({"a"})}};
    raw["conditions"] = Json::array({whitelist});
    CHECK(!Flag::FromJson(raw).unsupported_matcher);
    CHECK(Flag::FromJson(raw, OnlyAllKeys()).unsupported_matcher);
}

SPLIT_TEST(model_an_unsupported_matcher_replaces_every_condition_with_the_fallback_template) {
    Json raw = ValidFlag();
    raw["conditions"] = Json::array({Condition(), Condition("WHITELIST"), Condition()});
    const Flag f = Flag::FromJson(raw, OnlyAllKeys());
    CHECK(f.unsupported_matcher);
    CHECK_EQ(f.conditions.size(), std::size_t(1));
    const auto& c = f.conditions[0];
    CHECK(c.condition_type == split::core::ConditionType::kRollout);
    CHECK_EQ(c.matchers.size(), std::size_t(1));
    CHECK(!c.matchers[0].negate);
    CHECK(std::holds_alternative<split::core::kind::AllKeys>(c.matchers[0].kind));
    CHECK_EQ(c.partitions.size(), std::size_t(1));
    CHECK_EQ(c.partitions[0].treatment, split::core::labels::kControl);
    CHECK_EQ(c.partitions[0].size, 100.0);
    CHECK(c.label == std::optional<std::string>(split::core::labels::kUnsupportedMatcher));

    // The fallback is for the one flag; one without an unsupported matcher is not marked.
    raw["conditions"] = Json::array({Condition(), Condition()});
    const Flag fine = Flag::FromJson(raw, OnlyAllKeys());
    CHECK(!fine.unsupported_matcher);
    CHECK_EQ(fine.conditions.size(), std::size_t(2));
}

SPLIT_TEST(model_flag_status_is_active_only_for_the_word_active) {
    Json raw = ValidFlag();
    CHECK(Flag::FromJson(raw).status == split::core::Status::kActive);
    raw["status"] = "ARCHIVED";
    CHECK(Flag::FromJson(raw).status == split::core::Status::kArchived);
    raw["status"] = "active";
    CHECK(Flag::FromJson(raw).status == split::core::Status::kArchived);
}

SPLIT_TEST(model_parse_reports_invalid_json_as_a_parse_error) {
    bool threw = false;
    try {
        Flag::Parse("{not json");
    } catch (const ParseError&) {
        threw = true;
    }
    CHECK(threw);
    threw = false;
    try {
        RuleBasedSegment::Parse("[");
    } catch (const ParseError&) {
        threw = true;
    }
    CHECK(threw);
    CHECK_EQ(Flag::Parse(ValidFlag().dump()).name, "f");
    CHECK_EQ(RuleBasedSegment::Parse(ValidSegment().dump()).name, "s");
}

SPLIT_TEST(model_rule_based_segment_reads_and_checks_every_field) {
    CHECK_EQ(SegmentError(Json::array()), TypeMessage("rule-based segment", "an object"));
    for (const char* name : {"name", "trafficTypeName", "changeNumber", "status"}) {
        Json raw = ValidSegment();
        raw.erase(name);
        CHECK_EQ(SegmentError(raw), std::string("missing field ") + name);
    }
    const RuleBasedSegment s = RuleBasedSegment::FromJson(ValidSegment());
    CHECK_EQ(s.name, "s");
    CHECK_EQ(s.traffic_type_name, "user");
    CHECK_EQ(s.change_number, 9);
    CHECK(s.status == split::core::Status::kActive);
    CHECK(s.excluded_keys.empty());
    CHECK(s.excluded_segments.empty());
    Json raw = ValidSegment();
    raw["status"] = "ARCHIVED";
    CHECK(RuleBasedSegment::FromJson(raw).status == split::core::Status::kArchived);
}

SPLIT_TEST(model_rule_based_segment_exclusions) {
    Json raw = ValidSegment();
    raw["excluded"] = 5;
    CHECK_EQ(SegmentError(raw), TypeMessage("excluded", "an object"));
    raw["excluded"] = Json{{"keys", "k"}};
    CHECK_EQ(SegmentError(raw), TypeMessage("keys", "an array"));
    raw["excluded"] = Json{{"keys", Json::array({"k", 1})}};
    CHECK_EQ(SegmentError(raw), TypeMessage("keys", "a string"));
    raw["excluded"] = Json{{"segments", 5}};
    CHECK_EQ(SegmentError(raw), TypeMessage("segments", "an array"));
    raw["excluded"] = Json{{"segments", Json::array({Json{{"type", "standard"}}})}};
    CHECK_EQ(SegmentError(raw), "missing field name");

    raw["excluded"] = Json{{"keys", Json::array({"a", "b"})},
                           {"segments", Json::array({Json{{"name", "x"}, {"type", "rule-based"}},
                                                     Json{{"name", "y"}, {"type", "standard"}}, Json{{"name", "z"}}})}};
    const RuleBasedSegment s = RuleBasedSegment::FromJson(raw);
    CHECK_EQ(s.excluded_keys.size(), std::size_t(2));
    CHECK(s.excluded_keys.count("a") == 1 && s.excluded_keys.count("b") == 1);
    CHECK_EQ(s.excluded_segments.size(), std::size_t(3));
    CHECK(s.excluded_segments[0].kind == split::core::ExcludedSegmentType::kRuleBased);
    CHECK(s.excluded_segments[1].kind == split::core::ExcludedSegmentType::kStandard);
    CHECK(s.excluded_segments[2].kind == split::core::ExcludedSegmentType::kStandard);
    CHECK_EQ(s.excluded_segments[2].name, "z");
}

SPLIT_TEST(model_rule_based_segment_with_an_unsupported_matcher_uses_the_template) {
    Json raw = ValidSegment();
    raw["conditions"] = Json::array({Condition("WHITELIST")});
    const RuleBasedSegment s = RuleBasedSegment::FromJson(raw, OnlyAllKeys());
    CHECK(s.unsupported_matcher);
    CHECK_EQ(s.conditions.size(), std::size_t(1));
    CHECK(!RuleBasedSegment::FromJson(ValidSegment(), OnlyAllKeys()).unsupported_matcher);
}

// A "large" excluded segment is its own kind; other types are unchanged (rule-based, standard, missing = standard).
SPLIT_TEST(model_rule_based_segment_parses_a_large_excluded_segment) {
    Json raw = Json{{"name", "s"},
                    {"trafficTypeName", "user"},
                    {"changeNumber", 1},
                    {"status", "ACTIVE"},
                    {"conditions", Json::array()},
                    {"excluded", Json{{"keys", Json::array()},
                                      {"segments", Json::array({Json{{"name", "big"}, {"type", "large"}},
                                                                Json{{"name", "x"}, {"type", "unknown"}}})}}}};
    const RuleBasedSegment s = RuleBasedSegment::FromJson(raw);
    CHECK(s.excluded_segments[0].kind == split::core::ExcludedSegmentType::kLarge);
    CHECK(s.excluded_segments[1].kind == split::core::ExcludedSegmentType::kStandard);
}
