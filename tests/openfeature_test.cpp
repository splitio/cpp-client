#include <any>
#include <chrono>
#include <clocale>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "check.hpp"
#include "core/json.hpp"
#include "mock_server.hpp"
#include "openfeature/openfeature_api.h"
#include "split/client_side.hpp"
#include "split/openfeature.hpp"
#include "split/server_side.hpp"

using openfeature::ErrorCode;
using openfeature::EvaluationContext;
using openfeature::Reason;
using split::core::Json;

namespace {

Json MakeFlag(const std::string& name, const std::string& treatment, const std::string& attribute = "",
              bool killed = false) {
    const Json matcher = attribute.empty() ? Json{{"matcherType", "ALL_KEYS"}, {"negate", false}}
                                           : Json{{"matcherType", "EQUAL_TO_BOOLEAN"},
                                                  {"negate", false},
                                                  {"keySelector", {{"trafficType", "user"}, {"attribute", attribute}}},
                                                  {"booleanMatcherData", true}};
    Json conditions = Json::array({Json{{"conditionType", "ROLLOUT"},
                                        {"label", "rule"},
                                        {"matcherGroup", {{"combiner", "AND"}, {"matchers", Json::array({matcher})}}},
                                        {"partitions", Json::array({Json{{"treatment", treatment}, {"size", 100}}})}}});
    return Json{{"name", name},
                {"seed", 7},
                {"killed", killed},
                {"defaultTreatment", "off"},
                {"trafficTypeName", "user"},
                {"status", "ACTIVE"},
                {"changeNumber", 1},
                {"algo", 2},
                {"configurations", {{treatment, "{\"size\":3}"}}},
                {"conditions", conditions}};
}

// Flags named "t0", "t1", ... with these treatments, after the fixed flags.
split::server_side::Config MakeLocalhostConfig(const std::vector<std::string>& treatments = {}) {
    static int n = 0;
    const auto dir = std::filesystem::temp_directory_path() /
                     ("split-of-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                      std::to_string(n++));
    std::filesystem::create_directories(dir);
    Json defs = Json::array({MakeFlag("b", "on"), MakeFlag("b2", "maybe"), MakeFlag("s", "blue"), MakeFlag("i", "42"),
                             MakeFlag("d", "3.5"), MakeFlag("o", "{\"a\":[1,true,\"x\"]}"),
                             MakeFlag("vip", "on", "vip"), MakeFlag("k", "on", "", true), MakeFlag("huge", "1e400"),
                             MakeFlag("tiny", "1e-310"), MakeFlag("i2", "4x")});
    Json unsupported = MakeFlag("unsup", "on");
    unsupported["conditions"][0]["matcherGroup"]["matchers"][0]["matcherType"] = "NOT_A_MATCHER";
    defs.push_back(unsupported);
    Json killed_control = MakeFlag("kc", "on", "", true);
    killed_control["defaultTreatment"] = "control";
    defs.push_back(killed_control);
    for (std::size_t i = 0; i < treatments.size(); ++i)
        defs.push_back(MakeFlag("t" + std::to_string(i), treatments[i]));
    const Json flags{{"ff", {{"d", defs}, {"s", -1}, {"t", 1}}}, {"rbs", {{"d", Json::array()}, {"s", -1}, {"t", -1}}}};
    std::ofstream(dir / "flags.json") << flags.dump();
    split::server_side::Config cfg;
    cfg.split_file = (dir / "flags.json").string();
    cfg.segment_directory = dir.string();
    cfg.logger = [](split::LogLevel, const std::string&) {};
    return cfg;
}

split::server_side::SplitFactory MakeFactory() {
    return split::server_side::SplitFactory("localhost", MakeLocalhostConfig());
}

// A networked SDK that cannot reach its service, so it never becomes ready.
split::server_side::SplitFactory UnreachableFactory() {
    split::server_side::Config cfg;
    cfg.urls = split::ServiceUrls::FromSplitProxy("http://127.0.0.1:9");
    cfg.streaming_enabled = false;
    cfg.flush_timeout = std::chrono::milliseconds(100);
    cfg.logger = [](split::LogLevel, const std::string&) {};
    return split::server_side::SplitFactory("openfeature-test-key", cfg);
}

EvaluationContext User(const std::string& key = "user-1") {
    return EvaluationContext::Builder().WithTargetingKey(key).build();
}

constexpr const char* kDevice = "device-1";

// A device-mode backend serving flags "b" (on) and "vip" (on for vip=true) and no memberships.
split_test::Response MakeDeviceBackend(const split_test::Request& r) {
    if (r.path == "/api/splitChanges") {
        const Json defs =
            r.Param("since") == "-1" ? Json::array({MakeFlag("b", "on"), MakeFlag("vip", "on", "vip")}) : Json::array();
        return {200, Json{{"ff", {{"d", defs}, {"s", r.Param("since") == "-1" ? -1 : 1}, {"t", 1}}},
                          {"rbs", {{"d", Json::array()}, {"s", -1}, {"t", -1}}}}
                         .dump()};
    }
    if (r.path.rfind("/api/memberships/", 0) == 0) {
        return {200, Json{{"ms", {{"k", Json::array()}}}, {"ls", {{"k", Json::array()}}}}.dump()};
    }
    return {404, ""};
}

struct DeviceImpressions {
    std::mutex mutex;
    std::vector<split::ImpressionData> list;

    std::size_t Count(const std::string& feature) {
        std::lock_guard<std::mutex> lock(mutex);
        std::size_t n = 0;
        for (const auto& d : list) n += d.impression.feature == feature ? 1 : 0;
        return n;
    }
};

split::client_side::SplitFactory DeviceFactory(const split_test::MockServer& server, DeviceImpressions& impressions) {
    split::client_side::Config cfg;
    cfg.urls = split::ServiceUrls::FromSplitProxy(server.Url());
    cfg.streaming_enabled = false;
    cfg.flush_timeout = std::chrono::milliseconds(100);
    cfg.logger = [](split::LogLevel, const std::string&) {};
    cfg.impression_listener = [&impressions](const split::ImpressionData& d) {
        std::lock_guard<std::mutex> lock(impressions.mutex);
        impressions.list.push_back(d);
    };
    return split::client_side::SplitFactory("openfeature-device-key", kDevice, cfg);
}

}  // namespace

SPLIT_TEST(openfeature_provider_maps_treatments_to_types) {
    auto f = MakeFactory();
    split::SplitProvider provider(f);
    CHECK(provider.Init(User()).ok());
    CHECK_EQ(provider.GetMetadata().name, "Split");

    const auto b = *provider.GetBooleanEvaluation("b", false, User());
    CHECK(b->GetValue() && b->GetReason() == Reason::kTargetingMatch &&
          b->GetVariant() == std::optional<std::string>("on"));
    CHECK(!b->GetErrorCode());
    CHECK(std::get<std::string>(b->GetFlagMetadata().data.at("config")) == "{\"size\":3}");
    const auto parse = *provider.GetBooleanEvaluation("b2", true, User());
    CHECK(parse->GetValue() && parse->GetErrorCode() == ErrorCode::kParseError && parse->GetReason() == Reason::kError);

    CHECK_EQ((*provider.GetStringEvaluation("s", "red", User()))->GetValue(), "blue");
    CHECK_EQ((*provider.GetIntegerEvaluation("i", 0, User()))->GetValue(), 42);
    CHECK(((*provider.GetIntegerEvaluation("s", 7, User()))->GetErrorCode() == ErrorCode::kParseError));
    CHECK((*provider.GetDoubleEvaluation("d", 0.0, User()))->GetValue() == 3.5);
    CHECK((*provider.GetDoubleEvaluation("i", 0.0, User()))->GetValue() == 42.0);

    CHECK(((*provider.GetIntegerEvaluation("i2", 7, User()))->GetErrorCode() == ErrorCode::kParseError));
    const auto huge = *provider.GetDoubleEvaluation("huge", 1.0, User());
    CHECK(huge->GetValue() == 1.0 && huge->GetErrorCode() == ErrorCode::kParseError);
    const auto tiny = *provider.GetDoubleEvaluation("tiny", 1.0, User());
    CHECK(!tiny->GetErrorCode() && tiny->GetValue() > 0.0 && tiny->GetValue() < 1e-300);

    const auto o = *provider.GetObjectEvaluation("o", openfeature::Value(), User());
    const openfeature::Value object = o->GetValue();
    const auto* map = object.AsStructure();
    CHECK(map != nullptr && map->count("a") == 1);
    if (map && map->count("a")) {
        const auto* list = map->at("a").AsList();
        CHECK(list && list->size() == 3 && (*list)[0].AsInt() == std::optional<int64_t>(1) &&
              (*list)[1].AsBool() == std::optional<bool>(true) &&
              (*list)[2].AsString() == std::optional<std::string>("x"));
    }
    const auto not_object = *provider.GetObjectEvaluation("i", openfeature::Value(5), User());
    CHECK(not_object->GetErrorCode() == ErrorCode::kParseError &&
          not_object->GetValue().AsInt() == std::optional<int64_t>(5));
    f.Destroy();
}

SPLIT_TEST(openfeature_provider_reasons_follow_the_matched_rule) {
    auto f = MakeFactory();
    split::SplitProvider provider(f);
    CHECK(provider.Init(User()).ok());
    const auto killed = *provider.GetBooleanEvaluation("k", true, User());
    CHECK(!killed->GetValue() && !killed->GetErrorCode() && killed->GetReason() == Reason::kDisabled &&
          killed->GetVariant() == std::optional<std::string>("off"));
    const auto regular =
        *provider.GetBooleanEvaluation("vip", true, EvaluationContext::Builder().WithTargetingKey("u").build());
    CHECK(!regular->GetValue() && !regular->GetErrorCode() && regular->GetReason() == Reason::kDefault);
    CHECK(regular->GetFlagMetadata().data.count("config") == 0);
    f.Destroy();
}

SPLIT_TEST(openfeature_provider_uses_configured_fallback_treatments) {
    split::server_side::Config cfg = MakeLocalhostConfig();
    cfg.fallback_treatments.by_flag.emplace("nope", split::FallbackTreatment{"on", std::string("{\"f\":1}")});
    split::server_side::SplitFactory f("localhost", cfg);
    split::SplitProvider provider(f);
    CHECK(provider.Init(User()).ok());
    const auto r = *provider.GetBooleanEvaluation("nope", false, User());
    CHECK(r->GetValue() && !r->GetErrorCode() && r->GetReason() == Reason::kDefault &&
          r->GetVariant() == std::optional<std::string>("on"));
    const auto config = r->GetFlagMetadata().data.find("config");
    CHECK(config != r->GetFlagMetadata().data.end() && std::get<std::string>(config->second) == "{\"f\":1}");
    f.Destroy();
}

SPLIT_TEST(openfeature_provider_fallback_for_an_existing_flag_has_reason_default) {
    split::server_side::Config cfg = MakeLocalhostConfig();
    cfg.fallback_treatments.global = split::FallbackTreatment{"on", std::nullopt};
    split::server_side::SplitFactory f("localhost", cfg);
    split::SplitProvider provider(f);
    CHECK(provider.Init(User()).ok());
    for (const char* name : {"unsup", "kc"}) {
        const auto r = *provider.GetBooleanEvaluation(name, false, User());
        CHECK(r->GetValue() && !r->GetErrorCode() && r->GetReason() == Reason::kDefault &&
              r->GetVariant() == std::optional<std::string>("on"));
    }
    const auto matched = *provider.GetBooleanEvaluation("b", false, User());
    CHECK(matched->GetValue() && matched->GetReason() == Reason::kTargetingMatch);
    f.Destroy();
}

SPLIT_TEST(openfeature_provider_control_from_an_existing_flag_is_not_flag_not_found) {
    auto f = MakeFactory();
    split::SplitProvider provider(f);
    CHECK(provider.Init(User()).ok());
    for (const char* name : {"unsup", "kc"}) {
        const auto r = *provider.GetStringEvaluation(name, "d", User());
        CHECK(r->GetValue() == "d" && r->GetErrorCode() == ErrorCode::kGeneral && r->GetReason() == Reason::kError);
        CHECK(r->GetErrorMessage() == std::optional<std::string>("the flag exists but evaluated to control"));
    }
    const auto missing = *provider.GetStringEvaluation("nope", "d", User());
    CHECK(missing->GetErrorCode() == ErrorCode::kFlagNotFound && missing->GetReason() == Reason::kDefault);
    f.Destroy();
}

SPLIT_TEST(openfeature_provider_reports_missing_keys_and_flags) {
    auto f = MakeFactory();
    split::SplitProvider provider(f);
    CHECK(provider.Init(User()).ok());
    const auto nokey = *provider.GetBooleanEvaluation("b", true, EvaluationContext::Builder().build());
    CHECK(nokey->GetValue() && nokey->GetErrorCode() == ErrorCode::kTargetingKeyMissing);
    const auto empty = *provider.GetStringEvaluation("s", "d", User(""));
    CHECK(empty->GetValue() == "d" && empty->GetErrorCode() == ErrorCode::kTargetingKeyMissing);
    const auto missing = *provider.GetStringEvaluation("nope", "d", User());
    CHECK(missing->GetValue() == "d" && missing->GetErrorCode() == ErrorCode::kFlagNotFound &&
          missing->GetReason() == Reason::kDefault);
    const auto bad_flag = *provider.GetStringEvaluation("  ", "d", User());
    CHECK(bad_flag->GetValue() == "d" && bad_flag->GetErrorCode() && bad_flag->GetReason() == Reason::kError);
    f.Destroy();
    const auto destroyed = *provider.GetBooleanEvaluation("b", false, User());
    CHECK(!destroyed->GetValue() && destroyed->GetErrorCode() == ErrorCode::kProviderFatal &&
          destroyed->GetReason() == Reason::kError);
    CHECK(!provider.Init(User()).ok());
}

SPLIT_TEST(openfeature_provider_not_ready_through_the_api) {
    auto f = UnreachableFactory();
    auto& api = openfeature::OpenFeatureAPI::GetInstance();
    api.SetProviderAndWait("not-ready", std::make_shared<split::SplitProvider>(f, std::chrono::milliseconds(100)));
    auto client = api.GetClient("not-ready");
    CHECK(client->GetProviderStatus() == openfeature::ProviderStatus::kError);
    const auto d = client->GetStringDetails("s", "fallback", User());
    CHECK(d.GetValue() == "fallback" && d.GetErrorCode() == ErrorCode::kProviderNotReady &&
          d.GetReason() == Reason::kError && !d.GetVariant());
    f.Destroy();
}

SPLIT_TEST(openfeature_attributes_reach_targeting_rules_through_the_api) {
    std::mutex mutex;
    std::vector<split::ImpressionData> impressions;
    split::server_side::Config cfg = MakeLocalhostConfig();
    cfg.impression_listener = [&](const split::ImpressionData& d) {
        std::lock_guard<std::mutex> lock(mutex);
        impressions.push_back(d);
    };
    split::server_side::SplitFactory f("localhost", cfg);
    auto& api = openfeature::OpenFeatureAPI::GetInstance();
    api.SetProviderAndWait("attributes", std::make_shared<split::SplitProvider>(f));
    auto client = api.GetClient("attributes");
    CHECK(client->GetProviderStatus() == openfeature::ProviderStatus::kReady);
    CHECK_EQ(api.GetProviderMetadata("attributes").name, "Split");

    // The targeting key and attributes come from the global, client and invocation contexts merged.
    api.SetEvaluationContext(EvaluationContext::Builder().WithTargetingKey("global-user").build());
    const auto vip = EvaluationContext::Builder().WithAttribute("vip", true).build();
    const auto regular = EvaluationContext::Builder().WithTargetingKey("user-1").WithAttribute("vip", false).build();
    const auto on = client->GetBooleanDetails("vip", false, vip);
    CHECK(on.GetValue() && on.GetReason() == Reason::kTargetingMatch && on.GetFlagKey() == "vip");
    CHECK(!client->GetBooleanValue("vip", true, regular));
    CHECK_EQ(client->GetIntegerValue("i", 0, regular), 42);
    const openfeature::Value object = client->GetObjectValue("o", openfeature::Value(), regular);
    CHECK(object.IsStructure());
    api.SetEvaluationContext(EvaluationContext::Builder().build());

    f.Destroy();
    std::lock_guard<std::mutex> lock(mutex);
    bool global_vip = false;
    for (const auto& d : impressions) {
        if (d.impression.feature == "vip" && d.impression.key_name == "global-user" && d.impression.treatment == "on" &&
            d.attributes && std::get<bool>(d.attributes->at("vip"))) {
            global_vip = true;
        }
    }
    CHECK(global_vip);
}

// A fractional number in the evaluation context must reach the SDK as a double: the OpenFeature Value rounds
// a double when it is read as an integer, so reading the integer first turned 4.3 into 4.
SPLIT_TEST(openfeature_fractional_attribute_is_not_rounded_to_an_integer) {
    std::mutex mutex;
    std::vector<split::ImpressionData> impressions;
    split::server_side::Config cfg = MakeLocalhostConfig();
    cfg.impression_listener = [&](const split::ImpressionData& d) {
        std::lock_guard<std::mutex> lock(mutex);
        impressions.push_back(d);
    };
    split::server_side::SplitFactory f("localhost", cfg);
    auto& api = openfeature::OpenFeatureAPI::GetInstance();
    api.SetProviderAndWait("numbers", std::make_shared<split::SplitProvider>(f));
    auto client = api.GetClient("numbers");
    const auto context = EvaluationContext::Builder()
                             .WithTargetingKey("user-1")
                             .WithAttribute("fraction", openfeature::Value(4.3))
                             .WithAttribute("whole", openfeature::Value(static_cast<int64_t>(7)))
                             .WithAttribute("negative", openfeature::Value(-2.5))
                             .build();
    client->GetBooleanValue("vip", false, context);
    f.Destroy();
    std::lock_guard<std::mutex> lock(mutex);
    bool seen = false;
    for (const auto& d : impressions) {
        if (d.impression.feature != "vip" || !d.attributes) continue;
        seen = true;
        const auto& attrs = *d.attributes;
        CHECK(std::holds_alternative<double>(attrs.at("fraction")));
        if (const auto* v = std::get_if<double>(&attrs.at("fraction"))) CHECK(*v == 4.3);
        CHECK(std::holds_alternative<double>(attrs.at("negative")));
        if (const auto* v = std::get_if<double>(&attrs.at("negative"))) CHECK(*v == -2.5);
        CHECK(std::holds_alternative<std::int64_t>(attrs.at("whole")));
        if (const auto* v = std::get_if<std::int64_t>(&attrs.at("whole"))) CHECK(*v == 7);
    }
    CHECK(seen);
}

SPLIT_TEST(openfeature_device_provider_evaluates_the_configured_target) {
    split_test::MockServer server(MakeDeviceBackend);
    DeviceImpressions impressions;
    auto f = DeviceFactory(server, impressions);
    CHECK_EQ(f.client().key().matching_key, kDevice);
    auto& api = openfeature::OpenFeatureAPI::GetInstance();
    api.SetProviderAndWait("device", std::make_shared<split::SplitProvider>(f));
    auto client = api.GetClient("device");
    CHECK(client->GetProviderStatus() == openfeature::ProviderStatus::kReady);

    const auto explicit_target = client->GetBooleanDetails("b", false, User(kDevice));
    CHECK(explicit_target.GetValue() && !explicit_target.GetErrorCode() &&
          explicit_target.GetReason() == Reason::kTargetingMatch);
    const auto omitted =
        client->GetBooleanDetails("vip", false, EvaluationContext::Builder().WithAttribute("vip", true).build());
    CHECK(omitted.GetValue() && !omitted.GetErrorCode() && omitted.GetReason() == Reason::kTargetingMatch);
    CHECK(!client->GetBooleanValue("vip", true, EvaluationContext::Builder().WithAttribute("vip", false).build()));
    CHECK(client->GetBooleanValue("b", false, User("")));

    f.Destroy();
    CHECK_EQ(impressions.Count("b"), static_cast<std::size_t>(2));
    CHECK_EQ(impressions.Count("vip"), static_cast<std::size_t>(2));
    std::lock_guard<std::mutex> lock(impressions.mutex);
    bool vip_attribute = false;
    for (const auto& d : impressions.list) {
        CHECK_EQ(d.impression.key_name, std::string(kDevice));
        if (d.impression.feature == "vip" && d.impression.treatment == "on" && d.attributes &&
            std::get<bool>(d.attributes->at("vip"))) {
            vip_attribute = true;
        }
    }
    CHECK(vip_attribute);
}

SPLIT_TEST(openfeature_device_provider_rejects_a_foreign_targeting_key) {
    split_test::MockServer server(MakeDeviceBackend);
    DeviceImpressions impressions;
    auto f = DeviceFactory(server, impressions);
    split::SplitProvider provider(f);
    CHECK(provider.Init(User(kDevice)).ok());

    const auto foreign = *provider.GetBooleanEvaluation("b", false, User("someone-else"));
    CHECK(!foreign->GetValue() && foreign->GetErrorCode() == ErrorCode::kInvalidContext &&
          foreign->GetReason() == Reason::kError && !foreign->GetVariant());
    const auto foreign_string = *provider.GetStringEvaluation("b", "d", User("someone-else"));
    CHECK(foreign_string->GetValue() == "d" && foreign_string->GetErrorCode() == ErrorCode::kInvalidContext);
    const auto target = *provider.GetBooleanEvaluation("b", false, User(kDevice));
    CHECK(target->GetValue() && !target->GetErrorCode());

    f.Destroy();
    CHECK_EQ(impressions.Count("b"), static_cast<std::size_t>(1));
    for (const auto& r : server.requests()) CHECK(r.path.find("someone-else") == std::string::npos);
}

SPLIT_TEST(openfeature_context_attributes_convert_to_split_attributes) {
    const auto when = std::chrono::system_clock::time_point(std::chrono::milliseconds(1700000000123));
    const auto attrs = split::SplitProvider::attributes(
        EvaluationContext::Builder()
            .WithAttribute("s", "x")
            .WithAttribute("sv", std::string_view("y"))
            .WithAttribute("i", 3)
            .WithAttribute("d", 1.5)
            .WithAttribute("l", std::vector<std::string>{"a"})
            .WithAttribute("t", when)
            .WithAttribute("vb", openfeature::Value(true))
            .WithAttribute("vi", openfeature::Value(int64_t{9}))
            .WithAttribute("vl", openfeature::Value(std::vector<openfeature::Value>{"p", "q"}))
            .WithAttribute("vt", openfeature::Value(when))
            .WithAttribute("skip", std::any(std::map<int, int>{}))
            .WithAttribute("skip_list", openfeature::Value(std::vector<openfeature::Value>{1}))
            .build());
    CHECK_EQ(attrs.size(), 10u);
    CHECK(std::get<std::string>(attrs.at("s")) == "x" && std::get<std::string>(attrs.at("sv")) == "y");
    CHECK(std::get<std::int64_t>(attrs.at("i")) == 3 && std::get<double>(attrs.at("d")) == 1.5);
    CHECK(std::get<std::vector<std::string>>(attrs.at("l")) == std::vector<std::string>{"a"});
    CHECK(std::get<std::int64_t>(attrs.at("t")) == 1700000000123 &&
          std::get<std::int64_t>(attrs.at("vt")) == 1700000000123);
    CHECK(std::get<bool>(attrs.at("vb")) && std::get<std::int64_t>(attrs.at("vi")) == 9);
    CHECK((std::get<std::vector<std::string>>(attrs.at("vl")) == std::vector<std::string>{"p", "q"}));
    CHECK(attrs.count("skip") == 0 && attrs.count("skip_list") == 0);
}

SPLIT_TEST(openfeature_unsigned_attributes_out_of_int64_range_are_skipped) {
    constexpr auto kInt64Max = std::numeric_limits<std::int64_t>::max();
    const auto attrs =
        split::SplitProvider::attributes(EvaluationContext::Builder()
                                             .WithAttribute("u64_max", std::numeric_limits<std::uint64_t>::max())
                                             .WithAttribute("u64_over", static_cast<std::uint64_t>(kInt64Max) + 1)
                                             .WithAttribute("u64_edge", static_cast<std::uint64_t>(kInt64Max))
                                             .WithAttribute("ull_over", static_cast<unsigned long long>(kInt64Max) + 1)
                                             .WithAttribute("size", std::size_t{5})
                                             .WithAttribute("u32_max", std::numeric_limits<std::uint32_t>::max())
                                             .WithAttribute("short", static_cast<short>(-3))
                                             .WithAttribute("i64_min", std::numeric_limits<std::int64_t>::min())
                                             .build());
    CHECK(attrs.count("u64_max") == 0 && attrs.count("u64_over") == 0 && attrs.count("ull_over") == 0);
    CHECK(std::get<std::int64_t>(attrs.at("u64_edge")) == kInt64Max);
    CHECK(std::get<std::int64_t>(attrs.at("size")) == 5);
    CHECK(std::get<std::int64_t>(attrs.at("u32_max")) == 4294967295);
    CHECK(std::get<std::int64_t>(attrs.at("short")) == -3);
    CHECK(std::get<std::int64_t>(attrs.at("i64_min")) == std::numeric_limits<std::int64_t>::min());
}

SPLIT_TEST(openfeature_numeric_treatments_follow_go_strconv) {
    const double inf = std::numeric_limits<double>::infinity();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    // nullopt: PARSE_ERROR.
    const std::vector<std::pair<std::string, std::optional<double>>> doubles = {
        {"3.5", 3.5},
        {"+3.5", 3.5},
        {"-0.25", -0.25},
        {".5", 0.5},
        {"5.", 5.0},
        {"1e3", 1000.0},
        {"1E+3", 1000.0},
        {"1_000.5", 1000.5},
        {"1e1_0", 1e10},
        {"0x1p-2", 0.25},
        {"0X1.8P1", 3.0},
        {"-0x_1p0", -1.0},
        {"inf", inf},
        {"+Inf", inf},
        {"-infinity", -inf},
        {"NaN", nan},
        {"1e-400", 0.0},
        {"1e-310", 1e-310},
        {"1.7976931348623157e308", std::numeric_limits<double>::max()},
        {"1e400", std::nullopt},
        {"-1e400", std::nullopt},
        {"0x1p1024", std::nullopt},
        {"nan(1)", std::nullopt},
        {"-nan", std::nullopt},
        {"+nan", std::nullopt},
        {"0x1A", std::nullopt},
        {"1,5", std::nullopt},
        {" 1", std::nullopt},
        {"1 ", std::nullopt},
        {"1__0", std::nullopt},
        {"_1", std::nullopt},
        {"1_", std::nullopt},
        {"1_.5", std::nullopt},
        {"1._5", std::nullopt},
        {"1e", std::nullopt},
        {"1e+", std::nullopt},
        {"1e_5", std::nullopt},
        {"e5", std::nullopt},
        {".", std::nullopt},
        {"infin", std::nullopt},
        {"infinityy", std::nullopt},
        {"0x", std::nullopt},
        {"0x.p1", std::nullopt},
        {"++1", std::nullopt},
        {"1.2.3", std::nullopt},
        {"0b101", std::nullopt},
        {"1p3", std::nullopt}};
    const std::vector<std::pair<std::string, std::optional<int64_t>>> ints = {
        {"42", 42},
        {"+42", 42},
        {"-42", -42},
        {"-0", 0},
        {"9223372036854775807", std::numeric_limits<int64_t>::max()},
        {"-9223372036854775808", std::numeric_limits<int64_t>::min()},
        {"9223372036854775808", std::nullopt},
        {"-9223372036854775809", std::nullopt},
        {"1_000", std::nullopt},
        {"0x10", std::nullopt},
        {"+-1", std::nullopt},
        {"++1", std::nullopt},
        {" 4", std::nullopt},
        {"4 ", std::nullopt},
        {"1.0", std::nullopt},
        {"1e3", std::nullopt},
        {"+", std::nullopt},
        {"-", std::nullopt}};
    std::vector<std::string> treatments;
    for (const auto& d : doubles) treatments.push_back(d.first);
    for (const auto& i : ints) treatments.push_back(i.first);
    split::server_side::SplitFactory f("localhost", MakeLocalhostConfig(treatments));
    split::SplitProvider provider(f);
    CHECK(provider.Init(User()).ok());
    for (std::size_t n = 0; n < doubles.size(); ++n) {
        const auto& [treatment, want] = doubles[n];
        const auto r = *provider.GetDoubleEvaluation("t" + std::to_string(n), -7.0, User());
        const bool ok = !want               ? r->GetErrorCode() == ErrorCode::kParseError && r->GetValue() == -7.0
                        : std::isnan(*want) ? !r->GetErrorCode() && std::isnan(r->GetValue())
                                            : !r->GetErrorCode() && r->GetValue() == *want;
        if (!ok) split_test::RecordFailure(__FILE__, __LINE__, "double treatment \"" + treatment + "\"");
    }
    for (std::size_t n = 0; n < ints.size(); ++n) {
        const auto& [treatment, want] = ints[n];
        const auto r = *provider.GetIntegerEvaluation("t" + std::to_string(doubles.size() + n), -7, User());
        const bool ok = want ? !r->GetErrorCode() && r->GetValue() == *want
                             : r->GetErrorCode() == ErrorCode::kParseError && r->GetValue() == -7;
        if (!ok) split_test::RecordFailure(__FILE__, __LINE__, "integer treatment \"" + treatment + "\"");
    }
    f.Destroy();
}

SPLIT_TEST(openfeature_numeric_treatments_ignore_the_process_locale) {
    split::server_side::SplitFactory f("localhost", MakeLocalhostConfig({"1,5"}));
    split::SplitProvider provider(f);
    CHECK(provider.Init(User()).ok());
    const std::string previous = std::setlocale(LC_NUMERIC, nullptr);
    const char* comma = nullptr;
    for (const char* name : {"de_DE.UTF-8", "de_DE.utf8", "de_DE", "fr_FR.UTF-8", "fr_FR.utf8"}) {
        if (std::setlocale(LC_NUMERIC, name) && std::string(std::localeconv()->decimal_point) == ",") {
            comma = name;
            break;
        }
    }
    if (comma == nullptr) {
        std::setlocale(LC_NUMERIC, previous.c_str());
        std::cout << "     (no comma-decimal locale installed; locale check skipped)\n";
        f.Destroy();
        return;
    }
    const auto d = *provider.GetDoubleEvaluation("d", 0.0, User());
    const auto tiny = *provider.GetDoubleEvaluation("tiny", 0.0, User());
    const auto local_comma = *provider.GetDoubleEvaluation("t0", 0.0, User());
    std::setlocale(LC_NUMERIC, previous.c_str());
    CHECK(!d->GetErrorCode() && d->GetValue() == 3.5);
    CHECK(!tiny->GetErrorCode() && tiny->GetValue() == 1e-310);
    CHECK(local_comma->GetErrorCode() == ErrorCode::kParseError);
    f.Destroy();
}
