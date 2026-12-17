#include <cmath>
#include <limits>
#include <string>
#include <unordered_map>

#include "check.hpp"
#include "core/error.hpp"
#include "core/evaluator.hpp"
#include "core/matcher.hpp"
#include "core/model.hpp"

// How numeric and date rules read the attributes the application passes.
//
// The server-side rules (the default, and what the shared conformance suite asks for) read an
// attribute as an integer and a date attribute as epoch seconds. The browser rules, used by the
// client-side SDK, follow the JavaScript browser SDK and the Dart SDK: any number is compared as a
// number and a date attribute is epoch milliseconds, like the rule's own value.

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
};

Json Unary(const char* type, const char* data_type, double value, bool negate = false) {
    return Json{{"matcherType", type},
                {"negate", negate},
                {"keySelector", {{"trafficType", "user"}, {"attribute", "a"}}},
                {"unaryNumericMatcherData", {{"dataType", data_type}, {"value", static_cast<std::int64_t>(value)}}}};
}

Json Between(const char* data_type, std::int64_t start, std::int64_t end) {
    return Json{{"matcherType", "BETWEEN"},
                {"negate", false},
                {"keySelector", {{"trafficType", "user"}, {"attribute", "a"}}},
                {"betweenMatcherData", {{"dataType", data_type}, {"start", start}, {"end", end}}}};
}

// "on" when the rule matches the attribute `a`, "off" otherwise.
std::string Eval(const Json& matcher, const Json& attribute, AttributeRules rules) {
    Json raw{{"name", "f"},
             {"trafficTypeName", "user"},
             {"seed", 1},
             {"status", "ACTIVE"},
             {"killed", false},
             {"defaultTreatment", "off"},
             {"changeNumber", 7},
             {"algo", 2},
             {"conditions", Json::array({{{"conditionType", "ROLLOUT"},
                                          {"matcherGroup", {{"combiner", "AND"}, {"matchers", Json::array({matcher})}}},
                                          {"partitions", Json::array({{{"treatment", "on"}, {"size", 100}}})},
                                          {"label", "rule"}}})}};
    ParseOptions options;
    options.attribute_rules = rules;
    Data data;
    Flag flag = Flag::FromJson(raw, options);
    data.flags.emplace("f", std::move(flag));
    const Json attributes{{"a", attribute}};
    return LocalEvaluator().Evaluate(data, "k", std::nullopt, "f", &attributes).treatment;
}

std::string Browser(const Json& matcher, const Json& attribute) {
    return Eval(matcher, attribute, AttributeRules::kBrowser);
}
std::string Server(const Json& matcher, const Json& attribute) {
    return Eval(matcher, attribute, AttributeRules::kServer);
}

constexpr std::int64_t kJan2026 = 1767225600000;  // 2026-01-01T00:00:00Z in milliseconds
constexpr std::int64_t kDay = 86400000;
constexpr std::int64_t kMinute = 60000;

}  // namespace

SPLIT_TEST(attribute_rules_browser_compares_decimals_as_numbers) {
    const Json gte = Unary("GREATER_THAN_OR_EQUAL_TO", "NUMBER", 18);
    CHECK_EQ(Browser(gte, 21.5), std::string("on"));
    CHECK_EQ(Browser(gte, 30.0), std::string("on"));
    CHECK_EQ(Browser(gte, 18.0), std::string("on"));
    CHECK_EQ(Browser(gte, 17.5), std::string("off"));
    CHECK_EQ(Browser(gte, 21), std::string("on"));
    const Json lte = Unary("LESS_THAN_OR_EQUAL_TO", "NUMBER", 18);
    CHECK_EQ(Browser(lte, 17.5), std::string("on"));
    CHECK_EQ(Browser(lte, 18.5), std::string("off"));
    const Json eq = Unary("EQUAL_TO", "NUMBER", 18);
    CHECK_EQ(Browser(eq, 18.0), std::string("on"));
    CHECK_EQ(Browser(eq, 18.5), std::string("off"));
    const Json between = Between("NUMBER", 10, 20);
    CHECK_EQ(Browser(between, 15.5), std::string("on"));
    CHECK_EQ(Browser(between, 20.5), std::string("off"));
}

SPLIT_TEST(attribute_rules_browser_reads_numeric_strings_and_refuses_other_types) {
    const Json gte = Unary("GREATER_THAN_OR_EQUAL_TO", "NUMBER", 18);
    CHECK_EQ(Browser(gte, "21"), std::string("on"));
    CHECK_EQ(Browser(gte, " 21 "), std::string("on"));
    // The JavaScript SDK also reads "21.5". Here a string is read as the server rules read it,
    // as digits only; a decimal passed as text is not a number.
    CHECK_EQ(Browser(gte, "21.5"), std::string("off"));
    CHECK_EQ(Browser(gte, "abc"), std::string("off"));
    CHECK_EQ(Browser(gte, ""), std::string("off"));
    CHECK_EQ(Browser(gte, true), std::string("off"));
    CHECK_EQ(Browser(gte, Json::array({30})), std::string("off"));
    CHECK_EQ(Browser(gte, std::nan("")), std::string("off"));
}

SPLIT_TEST(attribute_rules_server_keeps_refusing_decimals) {
    const Json gte = Unary("GREATER_THAN_OR_EQUAL_TO", "NUMBER", 18);
    CHECK_EQ(Server(gte, 21.5), std::string("off"));
    CHECK_EQ(Server(gte, 30.0), std::string("off"));
    CHECK_EQ(Server(gte, 21), std::string("on"));
}

SPLIT_TEST(attribute_rules_browser_reads_date_attributes_as_milliseconds) {
    const Json gte = Unary("GREATER_THAN_OR_EQUAL_TO", "DATETIME", static_cast<double>(kJan2026));
    // November 2023 is before the rule's date; read as seconds it would be the year 55,000.
    CHECK_EQ(Browser(gte, 1700000000000), std::string("off"));
    CHECK_EQ(Browser(gte, 1780000000000), std::string("on"));
    // A date written in seconds is a date in January 1970 when read as milliseconds.
    CHECK_EQ(Browser(gte, 1780000000), std::string("off"));
    const Json lte = Unary("LESS_THAN_OR_EQUAL_TO", "DATETIME", static_cast<double>(kJan2026));
    CHECK_EQ(Browser(lte, 1700000000000), std::string("on"));
    CHECK_EQ(Browser(lte, 1780000000000), std::string("off"));
}

SPLIT_TEST(attribute_rules_browser_truncates_dates_to_the_minute_and_the_day) {
    const Json gte = Unary("GREATER_THAN_OR_EQUAL_TO", "DATETIME", static_cast<double>(kJan2026));
    CHECK_EQ(Browser(gte, kJan2026 - 1), std::string("off"));
    CHECK_EQ(Browser(gte, kJan2026 + kMinute - 1), std::string("on"));
    const Json eq = Unary("EQUAL_TO", "DATETIME", static_cast<double>(kJan2026));
    CHECK_EQ(Browser(eq, kJan2026 + kDay - 1), std::string("on"));
    CHECK_EQ(Browser(eq, kJan2026 + kDay), std::string("off"));
    CHECK_EQ(Browser(eq, kJan2026 - 1), std::string("off"));
    const Json between = Between("DATETIME", kJan2026, kJan2026 + kDay);
    CHECK_EQ(Browser(between, kJan2026 + kDay / 2), std::string("on"));
    CHECK_EQ(Browser(between, kJan2026 + kDay + kMinute), std::string("off"));
    CHECK_EQ(Browser(between, kJan2026 - kMinute), std::string("off"));
    // Inside the minute the range ends on, the value counts as that minute.
    CHECK_EQ(Browser(between, kJan2026 + kDay + kMinute - 1), std::string("on"));
}

SPLIT_TEST(attribute_rules_browser_accepts_a_decimal_date_and_refuses_an_invalid_one) {
    const Json gte = Unary("GREATER_THAN_OR_EQUAL_TO", "DATETIME", static_cast<double>(kJan2026));
    CHECK_EQ(Browser(gte, static_cast<double>(kJan2026) + 0.5), std::string("on"));
    CHECK_EQ(Browser(gte, std::nan("")), std::string("off"));
    CHECK_EQ(Browser(gte, "not a date"), std::string("off"));
}

// A number that is not finite is a value the rule cannot read, not a missing attribute: the rule does not
// match, and a negated rule is therefore true, as in the JavaScript browser SDK and the Dart SDK. A missing
// attribute is different: it makes a negated rule false.
SPLIT_TEST(attribute_rules_browser_negated_rule_is_true_for_a_non_finite_number) {
    const double inf = std::numeric_limits<double>::infinity();
    const Json gte = Unary("GREATER_THAN_OR_EQUAL_TO", "NUMBER", 18);
    const Json not_gte = Unary("GREATER_THAN_OR_EQUAL_TO", "NUMBER", 18, true);
    for (const double bad : {std::nan(""), inf, -inf}) {
        CHECK_EQ(Browser(gte, bad), std::string("off"));
        CHECK_EQ(Browser(not_gte, bad), std::string("on"));
    }
    const Json date = Unary("GREATER_THAN_OR_EQUAL_TO", "DATETIME", static_cast<double>(kJan2026), true);
    CHECK_EQ(Browser(date, std::nan("")), std::string("on"));
    const Json between = Between("NUMBER", 10, 20);
    Json not_between = between;
    not_between["negate"] = true;
    CHECK_EQ(Browser(between, inf), std::string("off"));
    CHECK_EQ(Browser(not_between, inf), std::string("on"));
    // A finite value is unchanged by negation.
    CHECK_EQ(Browser(not_gte, 21.5), std::string("off"));
    CHECK_EQ(Browser(not_gte, 17.5), std::string("on"));
    // A missing attribute still makes a negated rule false.
    CHECK_EQ(Browser(not_gte, Json(nullptr)), std::string("off"));
}

SPLIT_TEST(attribute_rules_server_treats_a_non_finite_number_as_missing) {
    const Json not_gte = Unary("GREATER_THAN_OR_EQUAL_TO", "NUMBER", 18, true);
    CHECK_EQ(Server(not_gte, std::nan("")), std::string("off"));
    CHECK_EQ(Server(not_gte, std::numeric_limits<double>::infinity()), std::string("off"));
}

SPLIT_TEST(attribute_rules_server_keeps_reading_date_attributes_as_seconds) {
    const Json gte = Unary("GREATER_THAN_OR_EQUAL_TO", "DATETIME", static_cast<double>(kJan2026));
    CHECK_EQ(Server(gte, 1700000000000), std::string("on"));
    CHECK_EQ(Server(gte, 1700000000), std::string("off"));
    CHECK_EQ(Server(gte, 1780000000), std::string("on"));
}

SPLIT_TEST(attribute_rules_default_is_the_server_rules) {
    ParseOptions options;
    CHECK(options.attribute_rules == AttributeRules::kServer);
}

namespace {

Json Whitelist(const char* type, const Json& items) {
    return Json{{"matcherType", type},
                {"negate", false},
                {"keySelector", {{"trafficType", "user"}, {"attribute", "a"}}},
                {"whitelistMatcherData", {{"whitelist", items}}}};
}

}  // namespace

SPLIT_TEST(attribute_rules_less_than_or_equal_includes_the_boundary) {
    const Json lte = Unary("LESS_THAN_OR_EQUAL_TO", "NUMBER", 18);
    CHECK_EQ(Browser(lte, 18.0), std::string("on"));
    CHECK_EQ(Browser(lte, 18), std::string("on"));
    CHECK_EQ(Server(lte, 18), std::string("on"));
    CHECK_EQ(Server(lte, 19), std::string("off"));
}

SPLIT_TEST(attribute_rules_between_refuses_an_attribute_that_is_not_an_integer) {
    const Json between = Between("NUMBER", 10, 20);
    CHECK_EQ(Server(between, 15), std::string("on"));
    CHECK_EQ(Server(between, "abc"), std::string("off"));
    CHECK_EQ(Server(between, true), std::string("off"));
}

SPLIT_TEST(attribute_rules_set_matchers_follow_dart_iterable_semantics) {
    const Json items = Json::array({"a", "b", "1", "true", "null", "[a]"});
    const Json equal = Whitelist("EQUAL_TO_SET", items);
    CHECK_EQ(Browser(equal, Json::array({"a", "b", 1, true, nullptr, Json::array({"a"})})), std::string("on"));
    CHECK_EQ(Browser(equal, Json::array({"a"})), std::string("off"));
    CHECK_EQ(Browser(equal, Json::array()), std::string("off"));
    CHECK_EQ(Browser(equal, Json::object({{"a", 1}})), std::string("off"));
    CHECK_EQ(Browser(equal, "a"), std::string("off"));
    CHECK_EQ(Browser(equal, 5), std::string("off"));

    const Json part = Whitelist("PART_OF_SET", items);
    CHECK_EQ(Browser(part, Json::array({"a"})), std::string("on"));
    CHECK_EQ(Browser(part, Json::array({"a", 1, true, nullptr})), std::string("on"));
    CHECK_EQ(Browser(part, Json::array({"a", "c"})), std::string("off"));
    CHECK_EQ(Browser(part, Json::array()), std::string("off"));
    CHECK_EQ(Browser(part, "a"), std::string("off"));

    CHECK_EQ(Browser(Whitelist("CONTAINS_ALL_OF_SET", Json::array({"a", "1"})), Json::array({"a", 1})),
             std::string("on"));
    CHECK_EQ(Browser(Whitelist("CONTAINS_ALL_OF_SET", Json::array()), Json::array({"a"})), std::string("off"));
    CHECK_EQ(Browser(Whitelist("CONTAINS_ANY_OF_SET", items), Json::array({"c", false, 1})), std::string("on"));
    CHECK_EQ(Browser(Whitelist("CONTAINS_ANY_OF_SET", items), Json::array({"c"})), std::string("off"));
}

SPLIT_TEST(attribute_rules_server_set_matchers_keep_python_semantics) {
    const Json items = Json::array({"a", "b"});
    CHECK_EQ(Server(Whitelist("EQUAL_TO_SET", items), "ab"), std::string("on"));
    CHECK_EQ(Server(Whitelist("EQUAL_TO_SET", items), Json::object({{"a", 1}, {"b", 2}})), std::string("on"));
    CHECK_EQ(Server(Whitelist("EQUAL_TO_SET", items), Json::array({"a", "b", 1})), std::string("off"));
    CHECK_EQ(Server(Whitelist("PART_OF_SET", items), Json::array({"a", 1})), std::string("off"));
}

SPLIT_TEST(attribute_rules_boolean_matcher_ignores_case_but_does_not_trim) {
    const auto boolean = [](const Json& expected) {
        return Json{{"matcherType", "EQUAL_TO_BOOLEAN"},
                    {"negate", false},
                    {"keySelector", {{"trafficType", "user"}, {"attribute", "a"}}},
                    {"booleanMatcherData", expected}};
    };
    CHECK_EQ(Browser(boolean(true), "true"), std::string("on"));
    CHECK_EQ(Browser(boolean(true), "TRUE"), std::string("on"));
    CHECK_EQ(Browser(boolean(true), "  TRUE\t"), std::string("off"));
    CHECK_EQ(Browser(boolean(true), "\ntrue\r"), std::string("off"));
    CHECK_EQ(Browser(boolean(true), "\r\n true \n\r"), std::string("off"));
    CHECK_EQ(Browser(boolean(true), "yes"), std::string("off"));
    CHECK_EQ(Browser(boolean(false), "False"), std::string("on"));
    CHECK_EQ(Browser(boolean(true), true), std::string("on"));
    CHECK_EQ(Browser(boolean(true), false), std::string("off"));
    CHECK_EQ(Browser(boolean(true), 1), std::string("off"));
    CHECK_EQ(Browser(boolean(1), "true"), std::string("on"));
    CHECK_EQ(Browser(boolean(0), "true"), std::string("off"));
    CHECK_EQ(Browser(boolean(0), "false"), std::string("on"));
    CHECK_EQ(Browser(boolean("true"), "true"), std::string("off"));
    CHECK_EQ(Server(boolean(true), "  TRUE\t"), std::string("on"));
}

SPLIT_TEST(attribute_rules_matcher_wire_form_checks_negate_and_numeric_value) {
    Json good = Unary("GREATER_THAN_OR_EQUAL_TO", "NUMBER", 18);
    ValidateMatcherDto(good);
    bool threw = false;
    Json bad_negate = good;
    bad_negate["negate"] = "no";
    try {
        ValidateMatcherDto(bad_negate);
    } catch (const split::core::ParseError&) {
        threw = true;
    }
    CHECK(threw);
    threw = false;
    Json bad_value = good;
    bad_value["unaryNumericMatcherData"]["value"] = "x";
    try {
        ValidateMatcherDto(bad_value);
    } catch (const split::core::ParseError&) {
        threw = true;
    }
    CHECK(threw);
}
