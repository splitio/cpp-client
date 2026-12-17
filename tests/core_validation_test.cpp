#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "check.hpp"
#include "core/input.hpp"
#include "core/int128.hpp"
#include "core/validation.hpp"

using split::core::Input;
using split::core::Int128;
using split::core::LogLevel;
using split::core::Logs;

namespace {

bool OnlyLog(const Logs& logs, LogLevel level, const std::string& message) {
    return logs.size() == 1 && logs[0].level == level && logs[0].message == message;
}

}  // namespace

SPLIT_TEST(int128_decimal_and_conversions) {
    CHECK_EQ(Int128::FromI64(0).ToDecimal(), std::string("0"));
    CHECK_EQ(Int128::FromI64(-12345).ToDecimal(), std::string("-12345"));
    CHECK_EQ(Int128::Max().ToDecimal(), std::string("170141183460469231731687303715884105727"));
    CHECK(Int128::FromI64(INT64_MIN).ToI64() == INT64_MIN);
    CHECK(!Int128::FromU64(UINT64_MAX).ToI64());
    CHECK(Int128::FromU64(UINT64_MAX).ToU64() == UINT64_MAX);
    CHECK(!Int128::FromI64(-1).ToU64());
}

SPLIT_TEST(input_py_str_and_repr) {
    CHECK_EQ(Input::Integer(Int128::FromI64(12345)).PyStr(), std::string("12345"));
    CHECK_EQ(Input::Floating(1.5).PyStr(), std::string("1.5"));
    CHECK_EQ(Input::List({Input::string("x")}).PyRepr(), std::string("['x']"));
    CHECK_EQ(Input::string("it's").PyRepr(), std::string("\"it's\""));
    CHECK_EQ(Input::boolean(true).PyRepr(), std::string("True"));
    CHECK_EQ(Input::Null().PyRepr(), std::string("None"));
}

SPLIT_TEST(validate_key_rules) {
    Logs logs;
    CHECK(!ValidateKey(logs, Input::Null(), "get_treatment"));
    CHECK(OnlyLog(logs, LogLevel::kError, "get_treatment: you passed a null key, key must be a non-empty string."));

    logs.clear();
    CHECK(!ValidateKey(logs, Input::string(std::string(251, 'a')), "get_treatment"));
    CHECK(OnlyLog(logs, LogLevel::kError, "get_treatment: key too long - must be 250 characters or less."));

    logs.clear();
    const auto converted = ValidateKey(logs, Input::Integer(Int128::FromI64(12345)), "get_treatment");
    CHECK(converted && converted->matching == "12345" && !converted->bucketing);
    CHECK(OnlyLog(logs, LogLevel::kWarning, "get_treatment: key 12345 is not of type string, converting."));

    logs.clear();
    CHECK(!ValidateKey(logs, Input::boolean(true), "get_treatment"));
    CHECK(OnlyLog(logs, LogLevel::kError, "get_treatment: you passed an invalid key, key must be a non-empty string."));

    logs.clear();
    const auto pair = ValidateKey(logs, Input::key(Input::string(" mk "), Input::string(" bk ")), "get_treatment",
                                  split::core::AttributeRules::kBrowser);
    CHECK(pair && pair->matching == "mk" && pair->bucketing == std::string("bk"));
    CHECK(logs.empty());

    logs.clear();
    CHECK(!ValidateKey(logs, Input::string("\xEF\xBB\xBF"), "get_treatment",
                       split::core::AttributeRules::kBrowser));
    CHECK(OnlyLog(logs, LogLevel::kError, "get_treatment: you passed an empty key, key must be a non-empty string."));

    logs.clear();
    const std::string padded(249, 'k');
    const auto trimmed = ValidateKey(logs, Input::string(" " + padded + " "), "get_treatment",
                                     split::core::AttributeRules::kBrowser);
    CHECK(trimmed && trimmed->matching == padded);
    CHECK(logs.empty());

    std::string utf16_limit;
    for (int i = 0; i < 125; ++i) utf16_limit += "\xF0\x9F\x98\x80";
    logs.clear();
    CHECK(ValidateKey(logs, Input::string(utf16_limit), "get_treatment", split::core::AttributeRules::kBrowser)
              .has_value());
    CHECK(!ValidateKey(logs, Input::string(utf16_limit + "\xF0\x9F\x98\x80"), "get_treatment",
                       split::core::AttributeRules::kBrowser)
               .has_value());

    logs.clear();
    CHECK(!ValidateKey(logs, Input::key(Input::string("mk"), Input::Null()), "get_treatment"));
    CHECK(OnlyLog(logs, LogLevel::kError,
                  "get_treatment: you passed a null bucketing_key, bucketing_key must be a non-empty string."));
}

SPLIT_TEST(validate_flag_names) {
    Logs logs;
    CHECK(ValidateFeatureFlagName(logs, Input::string("  my_flag "), "get_treatment") == std::string("my_flag"));
    CHECK(OnlyLog(logs, LogLevel::kWarning,
                  "get_treatment: feature flag name '  my_flag ' has extra whitespace, trimming."));

    logs.clear();
    CHECK(ValidateFeatureFlagName(logs, Input::string("\xEF\xBB\xBFmy_flag\xC2\xA0"), "get_treatment",
                                  split::core::AttributeRules::kBrowser) == std::string("my_flag"));
    CHECK_EQ(logs.size(), std::size_t{1});

    logs.clear();
    CHECK(!ValidateFeatureFlagName(logs, Input::string("\xEF\xBB\xBF"), "get_treatment",
                                   split::core::AttributeRules::kBrowser));
    CHECK_EQ(logs.size(), std::size_t{1});

    logs.clear();
    CHECK(!ValidateManagerFeatureFlagName(logs, Input::string("")));
    CHECK(OnlyLog(logs, LogLevel::kError,
                  "split: you passed an empty feature_flag_name, feature_flag_name must be a non-empty string."));

    logs.clear();
    const auto names = ValidateFeatureFlagsGetTreatments(
        logs, "get_treatments",
        Input::List({Input::string("my_flag"), Input::Integer(Int128::FromI64(5)), Input::string(" other_flag")}));
    CHECK(names && *names == (std::vector<std::string>{"my_flag", "other_flag"}));
    CHECK_EQ(logs.size(), std::size_t{2});

    logs.clear();
    CHECK(!ValidateFeatureFlagsGetTreatments(logs, "get_treatments", Input::List({Input::Null(), Input::string("")})));
    CHECK_EQ(logs.size(), std::size_t{2});
    CHECK(logs.size() == 2 && logs[1].message == "get_treatments: feature flag names must be a non-empty array.");
}

SPLIT_TEST(validate_attributes_drops_only_empty_names) {
    Logs logs;
    const auto attributes = ValidateAttributes(
        logs,
        Input::Map({"", " plan ", "other"}, {Input::string("ignored"), Input::string("pro"), Input::boolean(true)}),
        "get_treatment", split::core::AttributeRules::kBrowser);
    CHECK(attributes.has_value());
    if (attributes) {
        const split::core::Json normalized = attributes->ToEvaluationJson();
        CHECK(!normalized.contains(""));
        CHECK_EQ(normalized.at(" plan ").get<std::string>(), std::string("pro"));
        CHECK(normalized.at("other").get<bool>());
    }
    CHECK_EQ(logs.size(), std::size_t{1});
    CHECK(logs[0].level == LogLevel::kWarning);
}

SPLIT_TEST(validate_track_inputs) {
    Logs logs;
    const auto exists = [](std::string_view tt) { return tt == "user"; };
    CHECK(ValidateTrafficType(logs, Input::string("User"), true, exists) == std::string("user"));
    CHECK(OnlyLog(logs, LogLevel::kWarning,
                  "track: traffic type 'User' should be all lowercase - converting string to lowercase"));

    logs.clear();
    CHECK(!ValidateEventType(logs, Input::string("my conversion")));
    CHECK(logs.size() == 1 &&
          logs[0].message.rfind("track: you passed my conversion, an event name must adhere", 0) == 0);

    logs.clear();
    CHECK(ValidateEventType(logs, Input::string(std::string(80, 'a'))));
    CHECK(!ValidateEventType(logs, Input::string(std::string(81, 'a'))));

    logs.clear();
    CHECK(!ValidateValue(logs, Input::string("1")).valid);
    CHECK(OnlyLog(logs, LogLevel::kError, "track: value must be a number."));

    logs.clear();
    const auto props = ValidateProperties(logs, Input::Map({"p"}, {Input::List({Input::string("x")})}), "track");
    CHECK(props.valid);
    CHECK(OnlyLog(logs, LogLevel::kWarning, "track: Property ['x'] is of invalid type. Setting value to None"));

    logs.clear();
    const auto big = ValidateProperties(logs, Input::Map({"p"}, {Input::string(std::string(32768, 'x'))}), "track");
    CHECK(!big.valid);
    CHECK(OnlyLog(logs, LogLevel::kError,
                  "track: The maximum size allowed for the properties is 32768 bytes. Current one is 33793 bytes. "
                  "Event not queued"));
}

SPLIT_TEST(validate_factory_and_flag_sets) {
    Logs logs;
    CHECK(ValidateFactoryInstantiation(logs, Input::string("localhost")));
    CHECK(!ValidateFactoryInstantiation(logs, Input::string("")));
    CHECK(OnlyLog(logs, LogLevel::kError,
                  "factory_instantiation: you passed an empty sdk_key, sdk_key must be a non-empty string."));

    logs.clear();
    const auto sets = ValidateFlagSets(logs, Input::List({Input::string(" WEB "), Input::string("bad set!")}),
                                       "get_treatments_by_flag_sets");
    CHECK(sets == std::vector<std::string>{"web"});
    CHECK_EQ(logs.size(), std::size_t{3});
}

SPLIT_TEST(validate_limits_are_inclusive_at_their_edges) {
    Logs logs;
    // event type: 80 characters, and a digit may start it
    CHECK(ValidateEventType(logs, Input::string("0" + std::string(79, 'a'))));
    CHECK(ValidateEventType(logs, Input::string("9")));
    CHECK(ValidateEventType(logs, Input::string("a.b:c-d_e")));
    CHECK(!ValidateEventType(logs, Input::string("_a")));

    // flag set: 50 characters, and a digit may start it
    logs.clear();
    CHECK(ValidateFlagSets(logs, Input::List({Input::string("0" + std::string(49, 'a'))}), "op").size() == 1);
    CHECK(ValidateFlagSets(logs, Input::List({Input::string("a" + std::string(50, 'a'))}), "op").empty());
    CHECK(ValidateFlagSets(logs, Input::List({Input::string("9")}), "op").size() == 1);
    CHECK(ValidateFlagSets(logs, Input::List({Input::string("_a")}), "op").empty());

    // Dart estimates a 1024-byte event base, two bytes per UTF-16 code unit, eight per number and four per bool.
    logs.clear();
    CHECK(ValidateProperties(logs, Input::Map({"p"}, {Input::string(std::string(15871, 'x'))}), "track",
                             split::core::AttributeRules::kBrowser)
              .valid);
    CHECK(logs.empty());
    CHECK(!ValidateProperties(logs, Input::Map({"p"}, {Input::string(std::string(15872, 'x'))}), "track",
                              split::core::AttributeRules::kBrowser)
               .valid);
    CHECK_EQ(ValidateProperties(logs, Input::Null(), "track", split::core::AttributeRules::kBrowser).size,
             std::size_t{1024});
    logs.clear();
    const auto mixed = ValidateProperties(
        logs, Input::Map({"n", "b"}, {Input::Integer(Int128::FromI64(1)), Input::boolean(true)}), "track",
        split::core::AttributeRules::kBrowser);
    CHECK(mixed.valid);
    CHECK_EQ(mixed.size, std::size_t{1040});

    // properties: a warning only above 300 of them
    logs.clear();
    std::vector<std::string> names;
    std::vector<Input> values;
    for (int i = 0; i < 300; ++i) {
        names.push_back("p" + std::to_string(i));
        values.push_back(Input::Integer(Int128::FromI64(i)));
    }
    CHECK(ValidateProperties(logs, Input::Map(names, values), "track").valid);
    CHECK(logs.empty());
    names.push_back("extra");
    values.push_back(Input::Null());
    CHECK(ValidateProperties(logs, Input::Map(names, values), "track").valid);
    CHECK_EQ(logs.size(), std::size_t{1});
}
