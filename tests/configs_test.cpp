#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "check.hpp"
#include "core/error.hpp"
#include "core/json.hpp"
#include "mock_server.hpp"
#include "server_side/configs_core.hpp"
#include "split/server_side/configs.hpp"

using namespace std::chrono_literals;
using split::core::Json;
namespace cfg = split::core::configs;

namespace {

Json MakeMatcher(const std::string& type, Json data = Json::object(), const std::string& attribute = "") {
    Json m = {{"type", type}, {"negate", false}, {"data", std::move(data)}};
    if (!attribute.empty()) m["attribute"] = attribute;
    return m;
}

Json MakeCondition(std::vector<Json> matchers, const std::string& variant, const std::string& label) {
    return {{"type", "ROLLOUT"},
            {"label", label},
            {"matchers", Json(matchers)},
            {"partitions", Json::array({Json{{"variant", variant}, {"size", 100}}})}};
}

// `plain`: "vip" gets gold, everyone else silver.
Json PlainConfig() {
    return {{"identifier", "plain"},
            {"type", "standard"},
            {"changeNumber", 5},
            {"variants", {{"silver", {{"limit", 10}}}, {"gold", {{"limit", 100}}}}},
            {"targeting",
             {{"seed", 123},
              {"default", "silver"},
              {"conditions", Json::array({MakeCondition({MakeMatcher("WHITELIST", {{"values", Json::array({"vip"})}})},
                                                        "gold", "vips")})}}}};
}

Json AiConfig(const std::string& name, const std::string& subtype) {
    return {{"identifier", name},
            {"type", "ai"},
            {"subtype", subtype},
            {"changeNumber", 6},
            {"default", "v1"},
            {"variants",
             {{"v1",
               {{"provider", "openai"},
                {"model", "gpt-x"},
                {"system_prompt", "be brief"},
                {"user_prompt", "hello"},
                {"temperature", 0.5},
                {"max_tokens", "256"}}}}}};
}

Json SegmentConfig() {
    return {{"identifier", "seg"},
            {"type", "standard"},
            {"changeNumber", 7},
            {"variants", {{"on", Json::object()}, {"off", Json::object()}}},
            {"targeting",
             {{"seed", 1},
              {"default", "off"},
              {"conditions",
               Json::array({MakeCondition({MakeMatcher("IN_SEGMENT", {{"value", "beta"}})}, "on", "in beta")})}}}};
}

std::string Page(std::int64_t since, std::int64_t till, std::vector<Json> updated,
                 std::vector<std::string> removed = {}) {
    return Json{{"configs", {{"since", since}, {"till", till}, {"updated", Json(updated)}, {"removed", Json(removed)}}}}
        .dump();
}

bool WaitUntil(const std::function<bool()>& done, std::chrono::milliseconds timeout = 5s) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (done()) return true;
        std::this_thread::sleep_for(20ms);
    }
    return done();
}

split::ConfigsOptions OptionsFor(const split_test::MockServer& server) {
    split::ConfigsOptions options;
    options.configs_url = server.Url();
    options.events_url = server.Url();
    options.polling_interval = 1s;
    options.flush_timeout = 2s;
    options.logger = [](split::LogLevel, const std::string&) {};
    return options;
}

split_test::MockServer::Handler Serving(std::vector<Json> configs) {
    return [configs](const split_test::Request& request) {
        if (request.path == "/v1/configs") {
            const bool first = request.Param("since") == "-1";
            return split_test::Response(200, first ? Page(-1, 10, configs) : Page(10, 10, {}));
        }
        return split_test::Response(200);
    };
}

// The impressions of every bulk the server received, flattened to (feature, impression).
std::vector<std::pair<std::string, Json>> SentImpressions(const split_test::MockServer& server) {
    std::vector<std::pair<std::string, Json>> out;
    for (const auto& request : server.Requests("/testImpressions/bulk")) {
        for (const auto& feature : Json::parse(request.body)) {
            for (const auto& impression : feature["i"]) out.emplace_back(feature["f"].get<std::string>(), impression);
        }
    }
    return out;
}

}  // namespace

// ---- core: wire format ------------------------------------------------------------------------

SPLIT_TEST(configs_parse_changes_reads_a_page) {
    const auto changes = cfg::ParseChanges(Page(-1, 10, {PlainConfig()}, {"old"}));
    CHECK_EQ(changes.since, -1);
    CHECK_EQ(changes.till, 10);
    CHECK_EQ(changes.updated.size(), static_cast<std::size_t>(1));
    CHECK_EQ(changes.removed.size(), static_cast<std::size_t>(1));
    CHECK_EQ(changes.removed[0], std::string("old"));
}

SPLIT_TEST(configs_parse_changes_treats_a_zero_till_as_never_synced) {
    CHECK_EQ(cfg::ParseChanges(Page(-1, 0, {})).till, -1);
    CHECK_EQ(cfg::ParseChanges("{}").till, -1);
}

SPLIT_TEST(configs_parse_changes_rejects_malformed_bodies) {
    for (const char* body : {"not json", "[]", R"({"configs":3})", R"({"configs":{"updated":3}})"}) {
        bool threw = false;
        try {
            cfg::ParseChanges(body);
        } catch (const split::core::ParseError&) {
            threw = true;
        }
        CHECK(threw);
    }
}

SPLIT_TEST(configs_to_flag_without_targeting_serves_the_default_variant) {
    Json config = {{"identifier", "c"},
                   {"changeNumber", 3},
                   {"default", "b"},
                   {"variants", {{"a", {{"x", 1}}}, {"b", {{"y", 2}}}}}};
    const auto flag = cfg::ToFlag(config);
    CHECK_EQ(flag.name, std::string("c"));
    CHECK_EQ(flag.default_treatment, std::string("b"));
    CHECK_EQ(flag.change_number, static_cast<std::int64_t>(3));
    CHECK_EQ(flag.conditions.size(), static_cast<std::size_t>(1));
    CHECK_EQ(flag.conditions[0].partitions[0].treatment, std::string("b"));
    CHECK_EQ(flag.config_type, std::string("standard"));
    CHECK(flag.configurations.at("a").value() == R"({"x":1})");
    CHECK(!flag.unsupported_matcher);
}

SPLIT_TEST(configs_to_flag_picks_a_variant_when_no_default_is_named) {
    Json config = {{"identifier", "c"}, {"variants", {{"a", Json::object()}}}};
    CHECK_EQ(cfg::ToFlag(config).default_treatment, std::string("a"));
}

SPLIT_TEST(configs_to_flag_converts_targeting_rules) {
    const auto flag = cfg::ToFlag(PlainConfig());
    CHECK_EQ(flag.default_treatment, std::string("silver"));
    CHECK_EQ(flag.seed, static_cast<std::int64_t>(123));
    CHECK_EQ(flag.conditions.size(), static_cast<std::size_t>(1));
    CHECK(flag.conditions[0].label == std::optional<std::string>("vips"));
    CHECK(!flag.unsupported_matcher);
}

SPLIT_TEST(configs_to_flag_marks_segment_rules_unsupported) { CHECK(cfg::ToFlag(SegmentConfig()).unsupported_matcher); }

SPLIT_TEST(configs_to_flag_keeps_the_ai_type) {
    const auto flag = cfg::ToFlag(AiConfig("bot", "llm_call"));
    CHECK_EQ(flag.config_type, std::string("ai"));
    CHECK(cfg::IsLlmCall(flag));
    CHECK_EQ(std::string(cfg::EntityTypeOf(flag)), std::string("ai-config"));
    CHECK(!cfg::IsLlmCall(cfg::ToFlag(AiConfig("img", "image_gen"))));
    CHECK_EQ(std::string(cfg::EntityTypeOf(cfg::ToFlag(PlainConfig()))), std::string("config"));
}

SPLIT_TEST(configs_to_flag_rejects_configs_that_cannot_be_used) {
    Json no_name = {{"variants", {{"a", Json::object()}}}};
    Json no_variants = {{"identifier", "c"}};
    Json over = PlainConfig();
    over["targeting"]["conditions"][0]["partitions"] =
        Json::array({Json{{"variant", "gold"}, {"size", 70}}, Json{{"variant", "silver"}, {"size", 70}}});
    Json empty_condition = PlainConfig();
    empty_condition["targeting"]["conditions"][0]["matchers"] = Json::array();
    Json needs_data = PlainConfig();
    needs_data["targeting"]["conditions"][0]["matchers"] = Json::array({MakeMatcher("EQUAL_TO")});
    // Matchers that throw halfway through building their data; ASan on GCC 11 caught a leak here.
    Json needs_end = PlainConfig();
    needs_end["targeting"]["conditions"][0]["matchers"] = Json::array({MakeMatcher("BETWEEN")});
    needs_end["targeting"]["conditions"][0]["matchers"][0]["data"] = {{"value1", 1}};
    Json needs_semver_end = PlainConfig();
    needs_semver_end["targeting"]["conditions"][0]["matchers"] = Json::array({MakeMatcher("BETWEEN_SEMVER")});
    needs_semver_end["targeting"]["conditions"][0]["matchers"][0]["data"] = {{"value1", "1.0.0"}};
    for (const Json& config : {no_name, no_variants, over, empty_condition, needs_data, needs_end, needs_semver_end}) {
        bool threw = false;
        try {
            cfg::ToFlag(config);
        } catch (const split::core::ParseError&) {
            threw = true;
        }
        CHECK(threw);
    }
}

SPLIT_TEST(configs_removed_flag_is_archived) {
    const auto flag = cfg::RemovedFlag("gone", 9);
    CHECK_EQ(flag.name, std::string("gone"));
    CHECK(flag.status == split::core::Status::kArchived);
}

SPLIT_TEST(configs_llm_call_reads_each_field_on_its_own) {
    const auto call = cfg::ParseLlmCall(Json{{"provider", "openai"},
                                             {"model", 7},
                                             {"system_prompt", "s"},
                                             {"temperature", "0.25"},
                                             {"top_p", 0.9},
                                             {"max_tokens", 128.0}});
    CHECK_EQ(call.provider, std::string("openai"));
    CHECK_EQ(call.model, std::string(""));  // wrong type: unset, the rest unaffected
    CHECK_EQ(call.system_prompt, std::string("s"));
    CHECK(call.temperature == std::optional<double>(0.25));
    CHECK(call.top_p == std::optional<double>(0.9));
    CHECK(call.max_tokens == std::optional<std::int64_t>(128));
    const auto bad = cfg::ParseLlmCall(Json{{"max_tokens", 1.5}, {"temperature", "hot"}});
    CHECK(!bad.max_tokens);
    CHECK(!bad.temperature);
    CHECK(!cfg::ParseLlmCall(Json("text")).top_p);
}

// ---- client against a mock server -------------------------------------------------------------

SPLIT_TEST(configs_client_serves_variants_and_values) {
    split_test::MockServer server(Serving({PlainConfig(), AiConfig("bot", "llm_call"), SegmentConfig()}));
    split::ConfigsClient client("test-sdk-key", OptionsFor(server));
    client.BlockUntilReady(5s);
    CHECK(client.IsReady());

    const auto vip = client.GetConfig("plain", "vip");
    CHECK_EQ(vip.variant, std::string("gold"));
    CHECK_EQ(vip.value, std::string(R"({"limit":100})"));
    const auto other = client.GetConfig("plain", "someone");
    CHECK_EQ(other.variant, std::string("silver"));
    CHECK_EQ(other.value, std::string(R"({"limit":10})"));

    // No target: the default variant, no impression.
    CHECK_EQ(client.GetConfig("plain").variant, std::string("silver"));

    CHECK_EQ(client.GetConfig("missing", "vip").variant, std::string("control"));
    CHECK_EQ(client.GetConfig("missing", "vip").value, std::string("{}"));
    // A segment rule is not supported: control, not a guess.
    CHECK_EQ(client.GetConfig("seg", "u1").variant, std::string("control"));

    // Attributes and options are optional: pass them inline, or leave them out (an empty value is "none").
    CHECK_EQ(client.GetConfig("plain", "vip", {{"plan", std::string("pro")}}).variant, std::string("gold"));
    CHECK_EQ(client.GetConfig("plain", "vip", {}).variant, client.GetConfig("plain", "vip").variant);
    CHECK_EQ(client.GetConfig("plain", "vip", {}, {}).variant, std::string("gold"));
    CHECK_EQ(client.GetAiConfig("plain", "vip", {{"plan", std::string("pro")}}).variant, std::string("control"));
    client.Destroy();
}

SPLIT_TEST(configs_client_parses_ai_configs) {
    split_test::MockServer server(Serving({PlainConfig(), AiConfig("bot", "llm_call"), AiConfig("img", "image_gen")}));
    split::ConfigsClient client("test-sdk-key", OptionsFor(server));
    client.BlockUntilReady(5s);

    for (const auto& result : {client.GetAiConfig("bot", "u1"), client.GetAiConfig("bot")}) {
        CHECK_EQ(result.variant, std::string("v1"));
        CHECK(result.llm_call.has_value());
        if (!result.llm_call) continue;
        CHECK_EQ(result.llm_call->provider, std::string("openai"));
        CHECK_EQ(result.llm_call->model, std::string("gpt-x"));
        CHECK_EQ(result.llm_call->system_prompt, std::string("be brief"));
        CHECK_EQ(result.llm_call->user_prompt, std::string("hello"));
        CHECK(result.llm_call->temperature == std::optional<double>(0.5));
        CHECK(result.llm_call->max_tokens == std::optional<std::int64_t>(256));
        CHECK(!result.llm_call->top_p);
    }
    // A standard config or an unknown AI kind is not an llm_call: control.
    for (const char* name : {"plain", "img"}) {
        const auto result = client.GetAiConfig(name, "u1");
        CHECK_EQ(result.variant, std::string("control"));
        CHECK(!result.llm_call.has_value());
    }
    // GetConfig still returns an AI config's variant and value.
    CHECK_EQ(client.GetConfig("bot", "u1").variant, std::string("v1"));
    client.Destroy();
}

SPLIT_TEST(configs_client_lists_variants) {
    split_test::MockServer server(Serving({PlainConfig(), AiConfig("bot", "llm_call")}));
    split::ConfigsClient client("test-sdk-key", OptionsFor(server));
    client.BlockUntilReady(5s);

    const auto names = client.ConfigNames();
    CHECK_EQ(names.size(), static_cast<std::size_t>(2));
    const auto plain = client.config("plain");
    CHECK(plain.has_value());
    if (plain) {
        CHECK_EQ(plain->type, std::string("standard"));
        CHECK_EQ(plain->default_variant, std::string("silver"));
        CHECK_EQ(plain->variants.size(), static_cast<std::size_t>(2));
        CHECK_EQ(plain->variants.at("gold"), std::string(R"({"limit":100})"));
        CHECK_EQ(plain->change_number, static_cast<std::int64_t>(5));
    }
    const auto bot = client.config("bot");
    CHECK(bot.has_value());
    if (bot) {
        CHECK_EQ(bot->type, std::string("ai"));
        CHECK_EQ(bot->subtype, std::string("llm_call"));
    }
    CHECK(!client.config("missing").has_value());
    CHECK_EQ(client.Configs().size(), static_cast<std::size_t>(2));
    client.Destroy();
    CHECK(client.Configs().empty());
    CHECK(client.IsDestroyed());
}

SPLIT_TEST(configs_client_falls_back_to_the_default_poll_interval_for_a_non_positive_one) {
    split_test::MockServer server(Serving({PlainConfig()}));
    auto options = OptionsFor(server);
    options.polling_interval = 0ms;
    options.impressions_push_interval = -1ms;
    split::ConfigsClient client("test-sdk-key", options);
    client.BlockUntilReady(5s);
    CHECK(client.IsReady());
    // The first sync is two requests (the page, then the empty confirmation). The default period is
    // 60 s; the 1 s minimum would have polled again by now.
    std::this_thread::sleep_for(2500ms);
    CHECK_EQ(server.Requests("/v1/configs").size(), static_cast<std::size_t>(2));
    client.Destroy();
}

SPLIT_TEST(configs_client_applies_fallback_configs) {
    split_test::MockServer server(Serving({PlainConfig()}));
    auto options = OptionsFor(server);
    options.fallback_configs.global = split::FallbackTreatment{"safe", R"({"limit":1})"};
    split::ConfigsClient client("test-sdk-key", options);
    client.BlockUntilReady(5s);
    const auto result = client.GetConfig("missing", "u1");
    CHECK_EQ(result.variant, std::string("safe"));
    CHECK_EQ(result.value, std::string(R"({"limit":1})"));
    client.Destroy();
}

SPLIT_TEST(configs_client_sends_the_key_and_impressions_with_their_entity_type) {
    split_test::MockServer server(Serving({PlainConfig(), AiConfig("bot", "llm_call"), AiConfig("img", "image_gen")}));
    split::ConfigsClient client("test-sdk-key", OptionsFor(server));
    client.BlockUntilReady(5s);

    const auto requests = server.Requests("/v1/configs");
    CHECK(!requests.empty());
    if (!requests.empty()) {
        CHECK_EQ(requests[0].header("authorization"), std::string("Bearer test-sdk-key"));
        CHECK_EQ(requests[0].Param("since"), std::string("-1"));
    }

    client.GetConfig("plain", "vip");
    client.GetAiConfig("bot", "u1");
    client.GetAiConfig("img", "u1");
    client.GetConfig("missing", "u1");
    client.GetConfig("plain");  // no target: nothing recorded
    CHECK(client.Flush(5s));

    const auto sent = SentImpressions(server);
    CHECK_EQ(sent.size(), static_cast<std::size_t>(3));
    for (const auto& [feature, impression] : sent) {
        CHECK(impression.contains("et"));
        CHECK(!impression.contains("b"));
        CHECK(!impression.contains("pt"));
        if (feature == "plain") {
            CHECK_EQ(impression["et"].get<std::string>(), std::string("config"));
            CHECK_EQ(impression["t"].get<std::string>(), std::string("gold"));
            CHECK_EQ(impression["k"].get<std::string>(), std::string("vip"));
            CHECK_EQ(impression["r"].get<std::string>(), std::string("vips"));
        } else if (feature == "bot") {
            CHECK_EQ(impression["et"].get<std::string>(), std::string("ai-config"));
        } else {
            CHECK_EQ(feature, std::string("img"));
            CHECK_EQ(impression["r"].get<std::string>(), std::string("exception"));
        }
    }
    client.Destroy();
}

SPLIT_TEST(configs_client_follows_updates_and_removals) {
    std::atomic<bool> changed{false};
    split_test::MockServer server([&](const split_test::Request& request) {
        if (request.path != "/v1/configs") return split_test::Response(200);
        const std::string since = request.Param("since");
        if (since == "-1") return split_test::Response(200, Page(-1, 10, {PlainConfig(), AiConfig("bot", "llm_call")}));
        if (since == "10" && changed) return split_test::Response(200, Page(10, 20, {}, {"bot"}));
        return split_test::Response(200, Page(std::stoll(since), std::stoll(since), {}));
    });
    split::ConfigsClient client("test-sdk-key", OptionsFor(server));
    client.BlockUntilReady(5s);
    CHECK_EQ(client.GetAiConfig("bot", "u1").variant, std::string("v1"));

    changed = true;
    CHECK(WaitUntil([&] { return client.GetAiConfig("bot", "u1").variant == "control"; }));
    CHECK_EQ(client.ConfigNames().size(), static_cast<std::size_t>(1));
    client.Destroy();
}

SPLIT_TEST(configs_client_reports_not_ready_and_records_the_impression) {
    split_test::MockServer server([](const split_test::Request& request) {
        if (request.path == "/v1/configs") return split_test::Response(500);
        return split_test::Response(200);
    });
    split::ConfigsClient client("test-sdk-key", OptionsFor(server));

    bool timed_out = false;
    try {
        client.BlockUntilReady(300ms);
    } catch (const split::SdkError& e) {
        timed_out = e.kind() == split::SdkError::Kind::kTimeout;
    }
    CHECK(timed_out);
    CHECK(!client.IsReady());
    CHECK_EQ(client.GetConfig("plain").variant, std::string("control"));
    CHECK_EQ(client.GetConfig("plain", "u1").variant, std::string("control"));
    CHECK(client.Flush(5s));
    const auto sent = SentImpressions(server);
    CHECK_EQ(sent.size(), static_cast<std::size_t>(1));
    if (!sent.empty()) CHECK_EQ(sent[0].second["r"].get<std::string>(), std::string("not ready"));
    client.Destroy();
}

SPLIT_TEST(configs_client_sends_pending_impressions_on_destroy) {
    split_test::MockServer server(Serving({PlainConfig()}));
    split::ConfigsClient client("test-sdk-key", OptionsFor(server));
    client.BlockUntilReady(5s);
    client.GetConfig("plain", "vip");
    client.Destroy();
    CHECK_EQ(SentImpressions(server).size(), static_cast<std::size_t>(1));
    // After destroy every call returns control and nothing throws.
    CHECK_EQ(client.GetConfig("plain", "vip").variant, std::string("control"));
    CHECK(!client.Flush(1s));
    client.Destroy();
}

SPLIT_TEST(configs_client_rejects_an_invalid_sdk_key) {
    bool threw = false;
    try {
        split::ConfigsClient client("");
    } catch (const split::SdkError& e) {
        threw = e.kind() == split::SdkError::Kind::kInvalidSdkKey;
    }
    CHECK(threw);
}

#ifndef _WIN32
// The client survives a fork() as the parent, and the copy the child inherits does not hang it: the
// polling and delivery threads exist only in the parent.
SPLIT_TEST(configs_client_inherited_through_fork_returns_control) {
    split_test::MockServer server(Serving({PlainConfig()}));
    auto client = std::make_unique<split::ConfigsClient>("test-sdk-key", OptionsFor(server));
    client->BlockUntilReady(5s);
    CHECK_EQ(client->GetConfig("plain", "vip").variant, std::string("gold"));

    const pid_t pid = ::fork();
    CHECK(pid >= 0);
    if (pid == 0) {
        ::alarm(30);
        int code = 0;
        try {
            if (client->GetConfig("plain", "vip").variant != "control")
                code = 1;
            else if (client->GetConfig("plain").variant != "control")
                code = 2;
            else if (client->IsReady() || client->status().ready)
                code = 3;
            else if (client->Flush(200ms))
                code = 4;
            else if (!client->ConfigNames().empty() || !client->Configs().empty())
                code = 5;
            else if (client->config("plain").has_value())
                code = 6;
            else {
                bool threw = false;
                try {
                    client->BlockUntilReady(100ms);
                } catch (const split::SdkError&) {
                    threw = true;
                }
                if (!threw) code = 7;
            }
            if (code == 0) {
                client->Destroy();
                client.reset();  // must not join the threads that are not here
                split::ConfigsClient own("test-sdk-key", OptionsFor(server));
                own.BlockUntilReady(5s);
                if (own.GetConfig("plain", "vip").variant != "gold") code = 8;
                own.Destroy();
            }
        } catch (...) {
            code = 9;
        }
        ::_exit(code);
    }
    int status = 0;
    CHECK_EQ(::waitpid(pid, &status, 0), pid);
    CHECK(WIFEXITED(status));
    CHECK_EQ(WIFEXITED(status) ? WEXITSTATUS(status) : -1, 0);
    CHECK_EQ(client->GetConfig("plain", "someone").variant, std::string("silver"));
    client->Destroy();
}
#endif
