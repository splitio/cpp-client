#include <cmath>
#include <string>
#include <unordered_map>

#include "check.hpp"
#include "core/evaluator.hpp"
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

Json Unary(const char* type, const char* data_type, double value) {
    return Json{{"matcherType", type},
                {"negate", false},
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
