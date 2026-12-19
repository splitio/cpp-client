#include <cstddef>
#include <initializer_list>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "check.hpp"
#include "core/client.hpp"
#include "core/error.hpp"
#include "core/evaluator.hpp"
#include "core/input.hpp"

using namespace split::core;

namespace {

class Data : public EvaluationData {
public:
    std::unordered_map<std::string, Flag> flags;

    const Flag* flag(std::string_view name) const override {
        const auto it = flags.find(std::string(name));
        return it == flags.end() ? nullptr : &it->second;
    }
    const RuleBasedSegment* rule_based_segment(std::string_view) const override { return nullptr; }
    bool SegmentContains(std::string_view, std::string_view) const override { return false; }
    void Add(Flag flag) { flags.emplace(flag.name, std::move(flag)); }
};

class DeviceData : public Data {
public:
    bool LargeSegmentContains(std::string_view name, std::string_view key) const override {
        return name == "members" && key == "device-1";
    }
};

Flag MakeFlag(const std::string& name, const Json& matcher) {
    return Flag::FromJson(
        Json{{"name", name},
             {"trafficTypeName", "user"},
             {"seed", 1},
             {"status", "ACTIVE"},
             {"killed", false},
             {"defaultTreatment", "off"},
             {"changeNumber", 7},
             {"algo", 2},
             {"configurations", {{"on", "{\"a\":1}"}}},
             {"conditions", Json::array({{{"conditionType", "ROLLOUT"},
                                          {"matcherGroup", {{"combiner", "AND"}, {"matchers", Json::array({matcher})}}},
                                          {"partitions", Json::array({{{"treatment", "on"}, {"size", 100}}})},
                                          {"label", "rule"}}})}});
}

Json Dep(const std::string& target) {
    return Json{{"matcherType", "IN_SPLIT_TREATMENT"},
                {"negate", false},
                {"dependencyMatcherData", {{"split", target}, {"treatments", Json::array({"on"})}}}};
}

Json Dependency(const std::string& target) { return Dep(target); }

bool ParseFails(const Json& raw) {
    try {
        Flag::FromJson(raw);
        return false;
    } catch (const ParseError&) {
        return true;
    }
}

}  // namespace

SPLIT_TEST(evaluator_computed_result_carries_config_and_change_number) {
    Data d;
    d.Add(MakeFlag("f", Json{{"matcherType", "ALL_KEYS"}, {"negate", false}}));
    const auto r = LocalEvaluator().Evaluate(d, "k", std::nullopt, "f", nullptr);
    CHECK_EQ(r.treatment, std::string("on"));
    CHECK(r.config == std::optional<std::string>("{\"a\":1}"));
    CHECK(r.label == std::optional<std::string>("rule"));
    CHECK(r.change_number == std::optional<std::int64_t>(7));
    CHECK(!r.error);
}

SPLIT_TEST(evaluator_missing_rule_based_segment_is_an_exception) {
    Data d;
    d.Add(MakeFlag("f", Json{{"matcherType", "IN_RULE_BASED_SEGMENT"},
                             {"negate", false},
                             {"userDefinedSegmentMatcherData", {{"segmentName", "absent"}}}}));
    auto r = LocalEvaluator().Evaluate(d, "k", std::nullopt, "f", nullptr);
    CHECK_EQ(r.treatment, std::string("control"));
    CHECK(r.label == std::optional<std::string>("exception"));
    CHECK(!r.change_number);
    CHECK(r.error == std::optional<EvaluationError>(EvaluationError::kException));
    CHECK(r.exception == std::optional<std::string>("the flag definition is malformed or nested too deeply"));

    FallbackTreatmentsConfig fallback;
    fallback.global = FallbackTreatment{"safe", std::nullopt};
    r = LocalEvaluator(fallback).Evaluate(d, "k", std::nullopt, "f", nullptr);
    CHECK_EQ(r.treatment, std::string("safe"));
    CHECK(r.label == std::optional<std::string>("fallback - exception"));
}

SPLIT_TEST(evaluator_dependency_cycle_is_an_exception) {
    Data d;
    d.Add(MakeFlag("a", Dep("b")));
    d.Add(MakeFlag("b", Dep("a")));
    const auto r = LocalEvaluator().Evaluate(d, "k", std::nullopt, "a", nullptr);
    CHECK(r.label == std::optional<std::string>("exception"));
    CHECK(r.error == std::optional<EvaluationError>(EvaluationError::kException));
}

SPLIT_TEST(evaluator_missing_flag_is_not_found) {
    const auto r = LocalEvaluator().Evaluate(Data(), "k", std::nullopt, "nope", nullptr);
    CHECK_EQ(r.treatment, std::string("control"));
    CHECK(r.label == std::optional<std::string>("definition not found"));
    CHECK(r.error == std::optional<EvaluationError>(EvaluationError::kFlagNotFound));
}

SPLIT_TEST(evaluator_unsupported_matcher_uses_the_template) {
    Data d;
    d.Add(MakeFlag("f", Json{{"matcherType", "SOMETHING_NEW"}, {"negate", false}}));
    CHECK(d.flags.at("f").unsupported_matcher);
    const auto r = LocalEvaluator().Evaluate(d, "k", std::nullopt, "f", nullptr);
    CHECK_EQ(r.treatment, std::string("control"));
    CHECK(r.label == std::optional<std::string>("targeting rule type unsupported by sdk"));
}

SPLIT_TEST(evaluator_large_segment_membership_is_target_specific_and_keeps_regular_namespace_separate) {
    DeviceData d;
    d.Add(MakeFlag("large", Json{{"matcherType", "IN_LARGE_SEGMENT"},
                                 {"negate", false},
                                 {"userDefinedLargeSegmentMatcherData", {{"largeSegmentName", "members"}}}}));
    d.Add(MakeFlag("regular", Json{{"matcherType", "IN_SEGMENT"},
                                   {"negate", false},
                                   {"userDefinedSegmentMatcherData", {{"segmentName", "members"}}}}));
    CHECK(!d.flags.at("large").unsupported_matcher);
    const auto member = LocalEvaluator().Evaluate(d, "device-1", "different-bucketing-key", "large", nullptr);
    CHECK_EQ(member.treatment, std::string("on"));
    CHECK(member.config == std::optional<std::string>("{\"a\":1}"));
    CHECK_EQ(LocalEvaluator().Evaluate(d, "device-2", std::nullopt, "large", nullptr).treatment, std::string("off"));
    CHECK_EQ(LocalEvaluator().Evaluate(d, "device-1", std::nullopt, "regular", nullptr).treatment, std::string("off"));
}

SPLIT_TEST(evaluator_large_segment_negation_uses_known_membership) {
    DeviceData d;
    d.Add(MakeFlag("large", Json{{"matcherType", "IN_LARGE_SEGMENT"},
                                 {"negate", true},
                                 {"userDefinedLargeSegmentMatcherData", {{"largeSegmentName", "members"}}}}));
    CHECK_EQ(LocalEvaluator().Evaluate(d, "device-1", std::nullopt, "large", nullptr).treatment, std::string("off"));
    CHECK_EQ(LocalEvaluator().Evaluate(d, "device-2", std::nullopt, "large", nullptr).treatment, std::string("on"));
}

SPLIT_TEST(evaluator_unavailable_large_segments_fail_closed_even_when_negated) {
    for (const bool negate : {false, true}) {
        Data d;
        d.Add(MakeFlag("large", Json{{"matcherType", "IN_LARGE_SEGMENT"},
                                     {"negate", negate},
                                     {"userDefinedLargeSegmentMatcherData", {{"largeSegmentName", "members"}}}}));
        const auto r = LocalEvaluator().Evaluate(d, "device-1", std::nullopt, "large", nullptr);
        CHECK_EQ(r.treatment, std::string("control"));
        CHECK(r.error == std::optional<EvaluationError>(EvaluationError::kException));
        FallbackTreatmentsConfig fallback;
        fallback.global = FallbackTreatment{"safe", std::nullopt};
        CHECK_EQ(LocalEvaluator(fallback).Evaluate(d, "device-1", std::nullopt, "large", nullptr).treatment,
                 std::string("safe"));
    }
}

SPLIT_TEST(evaluator_negated_large_segment_on_a_missing_attribute_is_false_without_asking_the_segment) {
    // The rule is false for a missing attribute, so the (unavailable) large segment is never consulted and the
    // flag falls to its default treatment instead of failing closed to control.
    Data d;
    d.Add(MakeFlag("large", Json{{"matcherType", "IN_LARGE_SEGMENT"},
                                 {"negate", true},
                                 {"keySelector", {{"attribute", "missing"}}},
                                 {"userDefinedLargeSegmentMatcherData", {{"largeSegmentName", "members"}}}}));
    const auto r = LocalEvaluator().Evaluate(d, "device-1", std::nullopt, "large", nullptr);
    CHECK_EQ(r.treatment, std::string("off"));
    CHECK(!r.error);
    CHECK(r.label == std::optional<std::string>("default rule"));
}

SPLIT_TEST(evaluator_large_segment_on_a_missing_attribute_is_false_without_asking_the_segment) {
    // Both negation states: a backend without large segments (server-side) would throw if it were consulted.
    for (const bool negate : {false, true}) {
        Data d;
        d.Add(MakeFlag("large", Json{{"matcherType", "IN_LARGE_SEGMENT"},
                                     {"negate", negate},
                                     {"keySelector", {{"attribute", "missing"}}},
                                     {"userDefinedLargeSegmentMatcherData", {{"largeSegmentName", "members"}}}}));
        const auto r = LocalEvaluator().Evaluate(d, "device-1", std::nullopt, "large", nullptr);
        CHECK_EQ(r.treatment, std::string("off"));
        CHECK(!r.error);
        CHECK(r.label == std::optional<std::string>("default rule"));
    }
}

// A rule that reads an attribute the request does not carry is false, negated or not (Harness Developer Hub,
// "Missing attribute values"; the Dart and Java SDKs). Negation only inverts a rule that could be evaluated.
SPLIT_TEST(evaluator_negated_matcher_on_a_missing_attribute_is_false) {
    const Json whitelist = Json{{"whitelist", Json::array({"gold", "silver"})}};
    const auto treatment = [&](bool negate, const Json* attrs) {
        Data d;
        d.Add(MakeFlag("f", Json{{"matcherType", "WHITELIST"},
                                 {"negate", negate},
                                 {"keySelector", {{"attribute", "plan"}}},
                                 {"whitelistMatcherData", whitelist}}));
        return LocalEvaluator().Evaluate(d, "key", std::nullopt, "f", attrs).treatment;
    };
    const Json other = {{"unrelated", "x"}};
    const Json null_value = {{"plan", nullptr}};
    const Json not_an_object = Json::array({"gold"});
    for (const Json* attrs : {static_cast<const Json*>(nullptr), &other, &null_value, &not_an_object}) {
        CHECK_EQ(treatment(true, attrs), std::string("off"));   // negated: false, not true
        CHECK_EQ(treatment(false, attrs), std::string("off"));  // plain: false, as before
    }

    // With the attribute present, negation behaves as always.
    const Json gold = {{"plan", "gold"}};
    const Json free = {{"plan", "free"}};
    CHECK_EQ(treatment(false, &gold), std::string("on"));
    CHECK_EQ(treatment(true, &gold), std::string("off"));
    CHECK_EQ(treatment(false, &free), std::string("off"));
    CHECK_EQ(treatment(true, &free), std::string("on"));
}

// A value of the wrong type is not a missing one: the matcher says no and negation inverts that, as in the Dart
// and Java SDKs (the Developer Hub page says false; both SDKs negate).
SPLIT_TEST(evaluator_negated_matcher_on_a_wrong_type_attribute_still_negates) {
    Data d;
    d.Add(MakeFlag("f", Json{{"matcherType", "WHITELIST"},
                             {"negate", true},
                             {"keySelector", {{"attribute", "plan"}}},
                             {"whitelistMatcherData", {{"whitelist", Json::array({"gold"})}}}}));
    const Json number = {{"plan", 7}};
    CHECK_EQ(LocalEvaluator().Evaluate(d, "key", std::nullopt, "f", &number).treatment, std::string("on"));
}

SPLIT_TEST(evaluator_legacy_large_segment_definition_remains_unsupported) {
    DeviceData data;
    for (bool negate : {false, true}) {
        data.flags.clear();
        data.Add(MakeFlag("legacy", Json{{"matcherType", "IN_LARGE_SEGMENT"},
                                         {"negate", negate},
                                         {"userDefinedSegmentMatcherData", {{"segmentName", "members"}}}}));
        const auto r = LocalEvaluator().Evaluate(data, "device-1", std::nullopt, "legacy", nullptr);
        CHECK_EQ(r.treatment, std::string("control"));
        CHECK(r.label == std::optional<std::string>("targeting rule type unsupported by sdk"));
    }
}

SPLIT_TEST(model_rejects_large_segment_matchers_without_a_string_name) {
    for (const Json& data : {Json::object(), Json{{"largeSegmentName", 7}}, Json{{"largeSegmentName", nullptr}}}) {
        bool rejected = false;
        try {
            MakeFlag("large", Json{{"matcherType", "IN_LARGE_SEGMENT"},
                                   {"negate", false},
                                   {"userDefinedLargeSegmentMatcherData", data}});
        } catch (const ParseError&) {
            rejected = true;
        }
        CHECK(rejected);
    }
}

SPLIT_TEST(model_rejects_malformed_definitions) {
    Json good =
        Json{{"name", "f"},     {"trafficTypeName", "user"}, {"seed", 1},         {"status", "ACTIVE"},
             {"killed", false}, {"defaultTreatment", "off"}, {"changeNumber", 7}, {"conditions", Json::array()}};
    CHECK(!ParseFails(good));
    Json missing = good;
    missing.erase("seed");
    CHECK(ParseFails(missing));
    Json float_seed = good;
    float_seed["seed"] = 1.5;
    CHECK(ParseFails(float_seed));
    Json null_name = good;
    null_name["name"] = nullptr;
    CHECK(ParseFails(null_name));
    CHECK(ParseFails(Json::array()));
    CHECK(ParseFails(Json("text")));
    bool threw = false;
    try {
        Flag::Parse("{\"name\": ");
    } catch (const ParseError&) {
        threw = true;
    }
    CHECK(threw);
}

namespace {

// Definitions for `Client` that hold nothing: an evaluator that does not read definitions needs none.
class NoDefinitions : public ClientData {
public:
    const Flag* flag(std::string_view) const override { return nullptr; }
    const RuleBasedSegment* rule_based_segment(std::string_view) const override { return nullptr; }
    bool SegmentContains(std::string_view, std::string_view) const override { return false; }
    std::vector<std::string> FlagNamesBySets(const std::vector<std::string>&) const override { return {}; }
    bool TrafficTypeExists(std::string_view) const override { return true; }
};

// Answers from a fixed table instead of matching rules, as a remote evaluator would.
class TableEvaluator final : public Evaluator {
public:
    EvaluationResult Evaluate(const EvaluationData&, std::string_view, std::optional<std::string_view>,
                              std::string_view flag, const Json*) const noexcept override {
        if (flag != "from-table") return ControlResult(flag, std::nullopt, EvaluationError::kFlagNotFound);
        EvaluationResult result;
        result.treatment = "blue";
        result.label = "table";
        result.change_number = 42;
        return result;
    }
};

}  // namespace

// `Client` depends on the `Evaluator` interface, so another way of computing a treatment plugs in
// without touching validation, fallbacks or impressions.
SPLIT_TEST(client_uses_whatever_evaluator_it_is_given) {
    const NoDefinitions data;
    const TableEvaluator evaluator;
    const Client client(SdkState::kReady, data, evaluator, {}, 0);

    const auto known =
        client.GetTreatment(Method::kTreatment, Input::string("k"), Input::string("from-table"), Input::Null());
    CHECK_EQ(known.result.treatment, std::string("blue"));
    CHECK_EQ(known.impressions.size(), static_cast<std::size_t>(1));
    CHECK_EQ(known.impressions[0].impression.feature, std::string("from-table"));
    CHECK_EQ(known.impressions[0].impression.treatment, std::string("blue"));

    const auto unknown =
        client.GetTreatment(Method::kTreatment, Input::string("k"), Input::string("other"), Input::Null());
    CHECK_EQ(unknown.result.treatment, std::string("control"));
}

namespace {

// Flag set "s1" holds the one flag TableEvaluator knows; every other set is empty.
class SetData : public NoDefinitions {
public:
    std::vector<std::string> FlagNamesBySets(const std::vector<std::string>& sets) const override {
        for (const auto& set : sets) {
            if (set == "s1") return {"from-table"};
        }
        return {};
    }
};

std::size_t CountContaining(const Logs& logs, const std::string& text) {
    std::size_t n = 0;
    for (const auto& entry : logs) {
        if (entry.message.find(text) != std::string::npos) ++n;
    }
    return n;
}

Input Sets(std::initializer_list<const char*> names) {
    std::vector<Input> items;
    for (const char* name : names) items.push_back(Input::string(name));
    return Input::List(std::move(items));
}

}  // namespace

// As in the JavaScript SDK: a set outside the configured filter is named and ignored (its flags are never synced), and
// once the SDK is ready a set without flags is named, so a call that returns fewer treatments than expected says why.
SPLIT_TEST(client_by_flag_sets_warns_about_sets_outside_the_filter_and_sets_without_flags) {
    const SetData data;
    const TableEvaluator evaluator;
    ClientOptions options;
    options.flag_sets_filter = std::make_shared<const std::vector<std::string>>(std::vector<std::string>{"s1", "s2"});
    const Client client(SdkState::kReady, data, evaluator, options, 0);

    const auto out = client.GetTreatmentsByFlagSets(Method::kTreatmentsByFlagSets, Input::string("k"),
                                                    Sets({"s1", "s3", "s2"}), Input::Null());
    CHECK_EQ(out.result.size(), std::size_t{1});
    CHECK_EQ(CountContaining(out.logs,
                             "get_treatments_by_flag_sets: you passed s3 which is not part of the configured "
                             "FlagSetsFilter, ignoring Flag Set."),
             std::size_t{1});
    CHECK_EQ(CountContaining(out.logs,
                             "get_treatments_by_flag_sets: you passed s2 flag set that does not contain "
                             "cached feature flag names."),
             std::size_t{1});
    CHECK_EQ(CountContaining(out.logs, "you passed s1"), std::size_t{0});
    CHECK_EQ(CountContaining(out.logs, "s3 flag set that does not contain"), std::size_t{0});

    // Without a filter every valid set is looked up; a single empty set is named as well as the general warning.
    const Client unfiltered(SdkState::kReady, data, evaluator, {}, 0);
    const auto empty = unfiltered.GetTreatmentsByFlagSet(Method::kTreatmentsByFlagSet, Input::string("k"),
                                                         Input::string("s9"), Input::Null());
    CHECK(empty.result.empty());
    CHECK_EQ(CountContaining(empty.logs, "you passed s9 flag set that does not contain cached feature flag names"),
             std::size_t{1});
    CHECK_EQ(CountContaining(empty.logs, "No valid Flag set or no feature flags found"), std::size_t{1});
    CHECK_EQ(CountContaining(empty.logs, "FlagSetsFilter"), std::size_t{0});
}

// Before the SDK is ready no set has flags yet, so an empty set says nothing about the set.
SPLIT_TEST(client_by_flag_sets_does_not_call_a_set_empty_before_the_sdk_is_ready) {
    const SetData data;
    const TableEvaluator evaluator;
    const Client client(SdkState::kNotReady, data, evaluator, {}, 0);
    const auto out = client.GetTreatmentsByFlagSet(Method::kTreatmentsByFlagSet, Input::string("k"),
                                                   Input::string("s9"), Input::Null());
    CHECK_EQ(CountContaining(out.logs, "does not contain cached feature flag names"), std::size_t{0});
}

namespace {

class SegmentData : public Data {
public:
    bool SegmentContains(std::string_view name, std::string_view key) const override {
        return name == "blocked" && key == "bad";
    }
    std::unordered_map<std::string, RuleBasedSegment> segments;

    const RuleBasedSegment* rule_based_segment(std::string_view name) const override {
        const auto it = segments.find(std::string(name));
        return it == segments.end() ? nullptr : &it->second;
    }
};

Json AllKeysCondition() {
    return Json::array(
        {{{"conditionType", "ROLLOUT"},
          {"matcherGroup",
           {{"combiner", "AND"}, {"matchers", Json::array({{{"matcherType", "ALL_KEYS"}, {"negate", false}}})}}}}});
}

RuleBasedSegment MakeSegment(const std::string& name, const Json& excluded) {
    return RuleBasedSegment::FromJson(Json{{"name", name},
                                           {"trafficTypeName", "user"},
                                           {"changeNumber", 1},
                                           {"status", "ACTIVE"},
                                           {"conditions", AllKeysCondition()},
                                           {"excluded", excluded}});
}

Flag RuleBasedSegmentFlag(const std::string& flag, const std::string& segment) {
    return Flag::FromJson(Json{
        {"name", flag},
        {"trafficTypeName", "user"},
        {"seed", 1},
        {"status", "ACTIVE"},
        {"killed", false},
        {"defaultTreatment", "off"},
        {"changeNumber", 7},
        {"algo", 2},
        {"conditions",
         Json::array({{{"conditionType", "ROLLOUT"},
                       {"matcherGroup",
                        {{"combiner", "AND"},
                         {"matchers", Json::array({{{"matcherType", "IN_RULE_BASED_SEGMENT"},
                                                    {"negate", false},
                                                    {"userDefinedSegmentMatcherData", {{"segmentName", segment}}}}})}}},
                       {"partitions", Json::array({{{"treatment", "on"}, {"size", 100}}})},
                       {"label", "rule"}}})}});
}

}  // namespace

// A key in a nested segment's excluded keys is simply not in that nested segment (as in the JavaScript
// and Dart SDKs): the outer segment keeps scanning its other excluded segments. Any other key that the
// nested segment matches is excluded from the outer one.
SPLIT_TEST(evaluator_nested_rule_based_segment_excluded_keys_mean_not_in_the_nested_segment) {
    SegmentData data;
    data.segments.emplace("inner",
                          MakeSegment("inner", Json{{"keys", Json::array({"bad"})}, {"segments", Json::array()}}));
    data.segments.emplace(
        "outer", MakeSegment("outer", Json{{"keys", Json::array()},
                                           {"segments", Json::array({{{"name", "inner"}, {"type", "rule-based"}}})}}));
    // The standard segment "blocked" comes after the nested one and holds "bad".
    data.segments.emplace(
        "outer_later",
        MakeSegment("outer_later", Json{{"keys", Json::array()},
                                        {"segments", Json::array({{{"name", "inner"}, {"type", "rule-based"}},
                                                                  {{"name", "blocked"}, {"type", "standard"}}})}}));
    data.Add(RuleBasedSegmentFlag("f", "outer"));
    data.Add(RuleBasedSegmentFlag("g", "outer_later"));
    LocalEvaluator evaluator;
    CHECK_EQ(evaluator.Evaluate(data, "bad", std::nullopt, "f", nullptr).treatment, std::string("on"));
    CHECK_EQ(evaluator.Evaluate(data, "good", std::nullopt, "f", nullptr).treatment, std::string("off"));
    // "bad" is not in the nested segment, so the later excluded standard segment still excludes it.
    CHECK_EQ(evaluator.Evaluate(data, "bad", std::nullopt, "g", nullptr).treatment, std::string("off"));
    CHECK_EQ(evaluator.Evaluate(data, "other", std::nullopt, "g", nullptr).treatment, std::string("off"));
}

// A single partition is only taken for free when it covers everything; a smaller one still has to
// win the bucket, and a zero-size one never does.
SPLIT_TEST(evaluator_single_partition_smaller_than_the_whole_does_not_always_win) {
    Data data;
    data.Add(Flag::FromJson(Json{
        {"name", "f"},
        {"trafficTypeName", "user"},
        {"seed", 1},
        {"status", "ACTIVE"},
        {"killed", false},
        {"defaultTreatment", "off"},
        {"changeNumber", 7},
        {"algo", 2},
        {"conditions", Json::array({{{"conditionType", "ROLLOUT"},
                                     {"matcherGroup",
                                      {{"combiner", "AND"},
                                       {"matchers", Json::array({{{"matcherType", "ALL_KEYS"}, {"negate", false}}})}}},
                                     {"partitions", Json::array({{{"treatment", "on"}, {"size", 0}}})},
                                     {"label", "rule"}}})}}));
    CHECK_EQ(LocalEvaluator().Evaluate(data, "k", std::nullopt, "f", nullptr).treatment, std::string("control"));
}

namespace {

// Client-side data: the key "bad" is in the large segment "big".
class LargeSegmentData : public SegmentData {
public:
    bool LargeSegmentContains(std::string_view name, std::string_view key) const override {
        return name == "big" && key == "bad";
    }
    bool HasLargeSegments() const override { return true; }
};

Json LargeExclusion() {
    return Json{{"keys", Json::array()}, {"segments", Json::array({{{"name", "big"}, {"type", "large"}}})}};
}

}  // namespace

// A key in an excluded large segment is excluded client-side, as in the JavaScript SDK (Dart ignores them).
SPLIT_TEST(evaluator_client_side_large_excluded_segment_excludes_its_members) {
    LargeSegmentData data;
    data.segments.emplace("outer", MakeSegment("outer", LargeExclusion()));
    data.Add(RuleBasedSegmentFlag("f", "outer"));
    LocalEvaluator evaluator;
    CHECK_EQ(evaluator.Evaluate(data, "bad", std::nullopt, "f", nullptr).treatment, std::string("off"));
    CHECK_EQ(evaluator.Evaluate(data, "good", std::nullopt, "f", nullptr).treatment, std::string("on"));
}

// Server-side data has no large segments: the exclusion excludes nobody and does not fail the evaluation.
SPLIT_TEST(evaluator_server_side_large_excluded_segment_excludes_nobody) {
    SegmentData data;
    data.segments.emplace("outer", MakeSegment("outer", LargeExclusion()));
    data.Add(RuleBasedSegmentFlag("f", "outer"));
    LocalEvaluator evaluator;
    CHECK_EQ(evaluator.Evaluate(data, "bad", std::nullopt, "f", nullptr).treatment, std::string("on"));
}

SPLIT_TEST(evaluator_nested_evaluations_do_not_use_fallback_treatments) {
    FallbackTreatmentsConfig fallback;
    fallback.global = FallbackTreatment{"on", std::nullopt};
    LocalEvaluator evaluator(fallback);
    Data data;
    data.Add(MakeFlag("dependency", Dependency("missing")));
    Flag prerequisite = MakeFlag("prerequisite", Json{{"matcherType", "ALL_KEYS"}, {"negate", false}});
    prerequisite.prerequisites.push_back(Prerequisite{"missing", {"on"}});
    data.Add(std::move(prerequisite));

    CHECK_EQ(evaluator.Evaluate(data, "k", std::nullopt, "dependency", nullptr).treatment, std::string("off"));
    CHECK_EQ(evaluator.Evaluate(data, "k", std::nullopt, "prerequisite", nullptr).treatment, std::string("off"));
    CHECK_EQ(evaluator.Evaluate(data, "k", std::nullopt, "missing", nullptr).treatment, std::string("on"));
}
