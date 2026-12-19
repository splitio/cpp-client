#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "check.hpp"
#include "core/json.hpp"
#include "mock_server.hpp"
#include "runtime/api.hpp"
#include "runtime/http.hpp"
#include "runtime/storage.hpp"
#include "split/client_side.hpp"

using namespace std::chrono_literals;
using split::core::Json;

namespace {

Json MakeMatcher(const std::string& type, Json data = nullptr, const char* field = nullptr, bool negate = false) {
    Json m{{"keySelector", {{"trafficType", "user"}}}, {"matcherType", type}, {"negate", negate}};
    if (field != nullptr) m[field] = std::move(data);
    return m;
}

Json MakeCondition(Json m, const std::string& treatment, const std::string& label) {
    return Json{{"conditionType", "ROLLOUT"},
                {"matcherGroup", {{"combiner", "AND"}, {"matchers", Json::array({std::move(m)})}}},
                {"partitions", Json::array({Json{{"treatment", treatment}, {"size", 100}}})},
                {"label", label}};
}

Json MakeFlag(const std::string& name, Json conditions) {
    return Json{{"trafficTypeName", "user"},
                {"name", name},
                {"trafficAllocation", 100},
                {"trafficAllocationSeed", 1},
                {"seed", 1},
                {"status", "ACTIVE"},
                {"killed", false},
                {"defaultTreatment", "off"},
                {"changeNumber", 10},
                {"algo", 2},
                {"configurations", {{"on", "{\"c\":1}"}}},
                {"sets", Json::array({"s1"})},
                {"conditions", std::move(conditions)}};
}

Json SegmentFlag(const std::string& name, const std::string& segment, bool negate = false) {
    return MakeFlag(name, Json::array({MakeCondition(MakeMatcher("IN_SEGMENT", {{"segmentName", segment}},
                                                                 "userDefinedSegmentMatcherData", negate),
                                                     "on", "in segment")}));
}

Json LargeFlag(const std::string& name, const std::string& segment, bool negate = false) {
    return MakeFlag(name, Json::array({MakeCondition(MakeMatcher("IN_LARGE_SEGMENT", {{"largeSegmentName", segment}},
                                                                 "userDefinedLargeSegmentMatcherData", negate),
                                                     "on", "in large segment")}));
}

Json AttributeFlag(const std::string& name) {
    Json m = MakeMatcher("WHITELIST", {{"whitelist", Json::array({"gold"})}}, "whitelistMatcherData");
    m["keySelector"]["attribute"] = "plan";
    return MakeFlag(name, Json::array({MakeCondition(std::move(m), "on", "plan")}));
}

// "adult": the attribute `age` is at least 18. "since": the attribute `signup` is on or after 2026-01-01
// (a date rule, whose value is in milliseconds).
Json NumberRuleFlag(const std::string& name, const char* type, const char* data_type, std::int64_t value,
                    const char* attribute) {
    Json m = MakeMatcher(type, {{"dataType", data_type}, {"value", value}}, "unaryNumericMatcherData");
    m["keySelector"]["attribute"] = attribute;
    return MakeFlag(name, Json::array({MakeCondition(std::move(m), "on", name)}));
}

std::string MembershipsBody(const std::vector<std::string>& ms, const std::vector<std::string>& ls,
                            std::int64_t ls_cn = 1) {
    Json k = Json::array();
    for (const auto& n : ms) k.push_back({{"n", n}});
    Json lk = Json::array();
    for (const auto& n : ls) lk.push_back({{"n", n}});
    return Json{{"ms", {{"k", k}}}, {"ls", {{"k", lk}, {"cn", ls_cn}}}}.dump();
}

bool EndsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

template <typename F>
bool WaitUntil(F ready, int tries = 500) {
    for (int i = 0; i < tries; ++i) {
        if (ready()) return true;
        std::this_thread::sleep_for(10ms);
    }
    return ready();
}

struct Logs {
    std::mutex mutex;
    std::vector<std::string> lines;
    bool Contains(const std::string& text) {
        std::lock_guard<std::mutex> lock(mutex);
        for (const auto& l : lines) {
            if (l.find(text) != std::string::npos) return true;
        }
        return false;
    }
};

}  // namespace

SPLIT_TEST(device_memberships_parser_is_strict) {
    using split::runtime::ParseMemberships;
    const auto ok = ParseMemberships(R"({"ms":{"k":[{"n":"a"},{"n":"b"}]},"ls":{"k":[{"n":"L"}],"cn":7}})");
    CHECK((ok.segments == std::vector<std::string>{"a", "b"}));
    CHECK((ok.large_segments == std::vector<std::string>{"L"}));
    CHECK(!ok.segments_change_number);
    CHECK(ok.large_segments_change_number == std::optional<std::int64_t>(7));
    const std::vector<std::string> bad = {"[]",
                                          "not json",
                                          R"({"ms":{"k":[]}})",
                                          R"({"ls":{"k":[]}})",
                                          R"({"ms":{"k":{}},"ls":{"k":[]}})",
                                          R"({"ms":{},"ls":{"k":[]}})",
                                          R"({"ms":{"k":[{"n":""}]},"ls":{"k":[]}})",
                                          R"({"ms":{"k":[{"x":"a"}]},"ls":{"k":[]}})",
                                          R"({"ms":{"k":["a"]},"ls":{"k":[]}})",
                                          R"({"ms":{"k":[{"n":1}]},"ls":{"k":[]}})",
                                          R"({"ms":{"k":[]},"ls":{"k":[],"cn":"x"}})"};
    for (const auto& body : bad) {
        bool threw = false;
        try {
            ParseMemberships(body);
        } catch (const std::exception&) {
            threw = true;
        }
        if (!threw) CHECK(body.empty());
    }
}

SPLIT_TEST(device_storage_isolates_namespaces_and_keys) {
    using namespace split::runtime;
    InMemoryStorage device(FlagSetsFilter{}, true);
    CHECK(!device.snapshot()->MembershipsLoaded("dev"));
    bool unserved = false;
    try {
        device.snapshot()->SegmentContains("a", "dev");
    } catch (const std::runtime_error&) {
        unserved = true;
    }
    CHECK(unserved);
    MembershipState first;
    first.segments = {"a"};
    first.large_segments = {"L"};
    first.large_segments_change_number = 5;
    const auto before = device.snapshot();
    CHECK((device.ReplaceMemberships("dev", first) == NameSet{"L", "a"}));
    CHECK(!before->MembershipsLoaded("dev"));
    const auto snap = device.snapshot();
    CHECK(snap->SegmentContains("a", "dev"));
    CHECK(!snap->SegmentContains("L", "dev"));
    CHECK(snap->LargeSegmentContains("L", "dev"));
    CHECK(!snap->LargeSegmentContains("a", "dev"));
    bool foreign = false;
    try {
        snap->SegmentContains("a", "other");
    } catch (const std::runtime_error&) {
        foreign = true;
    }
    CHECK(foreign);
    MembershipState older;
    older.segments = {"b"};
    older.large_segments = {"M"};
    older.large_segments_change_number = 4;
    CHECK((device.ReplaceMemberships("dev", older) == NameSet{"a", "b"}));
    CHECK(device.snapshot()->SegmentContains("b", "dev"));
    CHECK(device.snapshot()->LargeSegmentContains("L", "dev"));
    CHECK(!device.snapshot()->LargeSegmentContains("M", "dev"));

    InMemoryStorage server;
    bool large_threw = false;
    try {
        server.snapshot()->LargeSegmentContains("L", "k");
    } catch (const std::runtime_error&) {
        large_threw = true;
    }
    CHECK(large_threw);
    bool replace_threw = false;
    try {
        server.ReplaceMemberships("dev", first);
    } catch (const std::logic_error&) {
        replace_threw = true;
    }
    CHECK(replace_threw);
}

SPLIT_TEST(device_storage_keeps_the_memberships_of_each_key_apart) {
    using namespace split::runtime;
    InMemoryStorage storage(FlagSetsFilter{}, true);
    MembershipState mom;
    mom.segments = {"family", "admins"};
    MembershipState kid;
    kid.segments = {"family"};
    CHECK((storage.ReplaceMemberships("mom", mom) == NameSet{"admins", "family"}));
    CHECK((storage.ReplaceMemberships("kid", kid) == NameSet{"family"}));
    const auto both = storage.snapshot();
    CHECK(both->SegmentContains("admins", "mom"));
    CHECK(!both->SegmentContains("admins", "kid"));
    CHECK(both->SegmentContains("family", "kid"));

    // A change for one key leaves the other alone, and a snapshot taken before it does not move.
    MembershipState kid_later;
    kid_later.segments = {"school"};
    CHECK((storage.ReplaceMemberships("kid", kid_later) == NameSet{"family", "school"}));
    CHECK(storage.snapshot()->SegmentContains("admins", "mom"));
    CHECK(storage.snapshot()->SegmentContains("school", "kid"));
    CHECK(both->SegmentContains("family", "kid"));

    // Forgetting a key makes it unserved; the others stay.
    CHECK(storage.RemoveMemberships("kid"));
    CHECK(!storage.RemoveMemberships("kid"));
    CHECK(!storage.snapshot()->MembershipsLoaded("kid"));
    bool threw = false;
    try {
        storage.snapshot()->SegmentContains("school", "kid");
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
    CHECK(storage.snapshot()->SegmentContains("admins", "mom"));
}

namespace {

// Serves flags and per-key memberships; memberships fail while `fail` is set.
struct DeviceBackend {
    std::atomic<bool> fail{false};
    // While set, an impressions post is held open (after the request has arrived) until
    // `release_impressions` is set, so a test can look at the SDK with a send in flight.
    std::atomic<bool> hold_impressions{false};
    std::atomic<bool> release_impressions{false};
    // The same for an events post; `release_impressions` frees both.
    std::atomic<bool> hold_events{false};
    // While above zero, impressions and events posts are answered this many milliseconds late.
    std::atomic<int> slow_posts_ms{0};
    std::mutex mutex;
    std::map<std::string, std::string> memberships;  // encoded key -> body
    std::unique_ptr<split_test::MockServer> server;

    DeviceBackend() {
        server = std::make_unique<split_test::MockServer>([this](const split_test::Request& r) -> split_test::Response {
            if (EndsWith(r.path, "/splitChanges")) {
                const bool first = r.Param("since") == "-1";
                const Json flags =
                    first ? Json::array({SegmentFlag("seg", "s1"), SegmentFlag("other_seg", "zz"),
                                         LargeFlag("large", "L1"), LargeFlag("not_large", "zz", true),
                                         AttributeFlag("plan"),
                                         NumberRuleFlag("adult", "GREATER_THAN_OR_EQUAL_TO", "NUMBER", 18, "age"),
                                         NumberRuleFlag("since", "GREATER_THAN_OR_EQUAL_TO", "DATETIME", 1767225600000,
                                                        "signup")})
                          : Json::array();
                return {200, Json{{"ff", {{"d", flags}, {"s", first ? -1 : 10}, {"t", 10}}},
                                  {"rbs", {{"d", Json::array()}, {"s", -1}, {"t", -1}}}}
                                 .dump()};
            }
            const bool post = EndsWith(r.path, "/testImpressions/bulk") || EndsWith(r.path, "/events/bulk");
            if (post && slow_posts_ms > 0) return {200, "", slow_posts_ms.load()};
            if ((EndsWith(r.path, "/testImpressions/bulk") && hold_impressions) ||
                (EndsWith(r.path, "/events/bulk") && hold_events)) {
                const auto give_up = std::chrono::steady_clock::now() + 10s;
                while (!release_impressions && std::chrono::steady_clock::now() < give_up) {
                    std::this_thread::sleep_for(2ms);
                }
                return {200, ""};
            }
            const std::string prefix = "/api/memberships/";
            if (r.raw_path.rfind(prefix, 0) == 0) {
                if (fail) return {500, "{}"};
                std::lock_guard<std::mutex> lock(mutex);
                const auto it = memberships.find(r.raw_path.substr(prefix.size()));
                return it == memberships.end() ? split_test::Response{404, "{}"}
                                               : split_test::Response{200, it->second};
            }
            return {200, ""};
        });
    }

    void set(const std::string& encoded_key, std::string body) {
        std::lock_guard<std::mutex> lock(mutex);
        memberships[encoded_key] = std::move(body);
    }

    std::size_t MembershipRequests() const {
        std::size_t n = 0;
        for (const auto& r : server->requests()) n += r.raw_path.rfind("/api/memberships/", 0) == 0 ? 1 : 0;
        return n;
    }
};

// A client-side configuration plus the device key to create its factory with.
struct DeviceConfig {
    split::client_side::Config config;
    std::string key;
};

split::client_side::SplitFactory MakeDeviceFactory(const std::string& sdk_key, const DeviceConfig& config) {
    return split::client_side::SplitFactory(sdk_key, config.key, config.config);
}

DeviceConfig MakeDeviceConfig(const DeviceBackend& backend, const std::string& key, const std::shared_ptr<Logs>& logs) {
    DeviceConfig config;
    config.key = key;
    config.config.set_split_proxy(backend.server->Url());
    config.config.set_streaming_enabled(false);
    config.config.set_features_refresh_rate(50ms);
    config.config.set_segments_refresh_rate(50ms);
    config.config.set_impressions_mode(split::ImpressionsMode::kDebug);
    config.config.set_log_level(split::LogLevel::kDebug);  // every line, as before levels existed
    config.config.set_logger([logs](split::LogLevel, const std::string& message) {
        std::lock_guard<std::mutex> lock(logs->mutex);
        logs->lines.push_back(message);
    });
    return config;
}

}  // namespace

SPLIT_TEST(device_factory_try_create_returns_the_factory_or_the_error_without_throwing) {
    DeviceBackend backend;
    backend.set("dev-1", MembershipsBody({"s1"}, {"L1"}));
    auto logs = std::make_shared<Logs>();
    const DeviceConfig config = MakeDeviceConfig(backend, "dev-1", logs);

    auto created = split::client_side::SplitFactory::TryCreate("device-sdk-key", "dev-1", config.config);
    CHECK(created.ok() && !created.error);
    split_test::AwaitReady(*created.value, 10s);
    CHECK_EQ(created.value->client().key().matching_key, "dev-1");
    CHECK_EQ(created.value->client().GetTreatment("seg"), "on");
    created.value->Destroy();

    // Each condition the constructor rejects comes back as an error of the same kind.
    const auto bad_sdk_key = split::client_side::SplitFactory::TryCreate("", "dev-1", config.config);
    CHECK(!bad_sdk_key.ok() && bad_sdk_key.error->kind() == split::SdkError::Kind::kInvalidSdkKey);
    const auto bad_device_key = split::client_side::SplitFactory::TryCreate("device-sdk-key", "", config.config);
    CHECK(!bad_device_key.ok() && bad_device_key.error->kind() == split::SdkError::Kind::kStart);
    const auto localhost = split::client_side::SplitFactory::TryCreate("localhost", "dev-1", config.config);
    CHECK(!localhost.ok() && localhost.error->kind() == split::SdkError::Kind::kStart);
    DeviceConfig no_limit = config;
    no_limit.config.set_device_max_response_bytes(0);
    const auto zero_limit = split::client_side::SplitFactory::TryCreate("device-sdk-key", "dev-1", no_limit.config);
    CHECK(!zero_limit.ok() && zero_limit.error->kind() == split::SdkError::Kind::kStart);

    // A pin that cannot be applied is rejected at creation instead of leaving the host unpinned.
    for (const std::vector<std::string>& pins : std::vector<std::vector<std::string>>{{}, {""}, {"sha256//a;b"}}) {
        DeviceConfig pinned = config;
        pinned.config.set_tls_pinned_public_keys("sdk.split.io", pins);
        const auto bad_pins = split::client_side::SplitFactory::TryCreate("device-sdk-key", "dev-1", pinned.config);
        CHECK(!bad_pins.ok() && bad_pins.error->kind() == split::SdkError::Kind::kStart);
        CHECK(std::string(bad_pins.error->what()).find("sdk.split.io") != std::string::npos);
    }
    DeviceConfig good_pins = config;
    good_pins.config.set_tls_pinned_public_keys("other.example.com", {"sha256//AAAA"});
    const auto pinned_ok = split::client_side::SplitFactory::TryCreate("device-sdk-key", "dev-1", good_pins.config);
    CHECK(pinned_ok.ok() && !pinned_ok.error);
    if (pinned_ok.value) pinned_ok.value->Destroy();
}

SPLIT_TEST(device_factory_reads_numeric_and_date_attributes_like_the_browser_sdk) {
    DeviceBackend backend;
    backend.set("dev-1", MembershipsBody({"s1"}, {"L1"}));
    auto logs = std::make_shared<Logs>();
    auto factory = MakeDeviceFactory("device-sdk-key", MakeDeviceConfig(backend, "dev-1", logs));
    split_test::AwaitReady(factory, 10s);
    CHECK(factory.IsReady());
    auto client = factory.client();

    // A decimal compares as a number.
    const split::Attributes adult{{"age", 21.5}};
    const split::Attributes child{{"age", 17.5}};
    CHECK_EQ(client.GetTreatment("adult", adult), "on");
    CHECK_EQ(client.GetTreatment("adult", child), "off");
    // One form of the call: attributes inline, a variable, or none; an empty value means none.
    CHECK_EQ(client.GetTreatment("adult", {{"age", 21.5}}), "on");
    CHECK_EQ(client.GetTreatment("adult", {}), client.GetTreatment("adult"));
    CHECK_EQ(client.GetTreatment("adult", adult, split::EvaluationOptions{}), "on");
    CHECK_EQ(client.GetTreatmentWithConfig("adult", {{"age", 17.5}}).treatment, "off");

    // A date attribute is in milliseconds, the unit of the rule's own date. 1700000000000 is
    // November 2023 and 1780000000000 is May 2026.
    const split::Attributes before{{"signup", std::int64_t(1700000000000)}};
    const split::Attributes after{{"signup", std::int64_t(1780000000000)}};
    CHECK_EQ(client.GetTreatment("since", before), "off");
    CHECK_EQ(client.GetTreatment("since", after), "on");
    factory.Destroy();
}

SPLIT_TEST(device_factory_syncs_memberships_and_enforces_its_key) {
    DeviceBackend backend;
    const std::string key = "user/1 \xC3\xA9";
    const std::string encoded = "user%2F1%20%C3%A9";
    backend.set(encoded, MembershipsBody({"s1"}, {"L1"}));
    backend.fail = true;
    auto logs = std::make_shared<Logs>();
    {
        auto factory = MakeDeviceFactory("device-sdk-key", MakeDeviceConfig(backend, key, logs));
        CHECK(WaitUntil([&] { return backend.MembershipRequests() >= 1; }));
        CHECK(!factory.IsReady());
        backend.fail = false;
        split_test::AwaitReady(factory, 10s);
        CHECK(factory.IsReady());
        CHECK_EQ(factory.client().key().matching_key, key);
        CHECK(WaitUntil([&] { return factory.status().mode == split::SyncMode::kPolling; }));
        auto client = factory.client();
        CHECK_EQ(client.GetTreatment("seg"), "on");
        CHECK_EQ(client.GetTreatment("other_seg"), "off");
        CHECK_EQ(client.GetTreatment("large"), "on");
        CHECK_EQ(client.GetTreatment("not_large"), "on");
        const split::Attributes gold{{"plan", std::string("gold")}};
        CHECK_EQ(client.GetTreatment("plan", gold), "on");
        CHECK_EQ(client.GetTreatment("plan"), "off");
        CHECK(client.GetTreatmentWithConfig("seg").config == std::optional<std::string>("{\"c\":1}"));
        CHECK((client.GetTreatments({"seg", "large"}) == split::Treatments{{"seg", "on"}, {"large", "on"}}));
        CHECK(client.Track("user", "checkout"));

        backend.fail = true;
        const auto seen = backend.MembershipRequests();
        CHECK(WaitUntil([&] { return backend.MembershipRequests() >= seen + 2; }));
        CHECK_EQ(client.GetTreatment("seg"), "on");
        CHECK_EQ(client.GetTreatment("large"), "on");
        CHECK(factory.IsReady());

        backend.set(encoded, MembershipsBody({}, {"L1"}, 2));
        backend.fail = false;
        CHECK(WaitUntil([&] { return client.GetTreatment("seg") == "off"; }));
        CHECK_EQ(client.GetTreatment("large"), "on");
        factory.Destroy();
        const auto after_destroy = backend.server->requests().size();
        std::this_thread::sleep_for(200ms);
        CHECK_EQ(backend.MembershipRequests() > 0, true);
        const auto later = backend.server->requests();
        for (std::size_t i = after_destroy; i < later.size(); ++i) {
            CHECK(later[i].raw_path.rfind("/api/memberships/", 0) != 0 && !EndsWith(later[i].path, "/splitChanges"));
        }
    }
    for (const auto& r : backend.server->requests()) {
        CHECK(r.path.find("segmentChanges") == std::string::npos);
        CHECK(r.path.find("largeSegmentDefinition") == std::string::npos);
        CHECK(r.path.find("auth") == std::string::npos);
        CHECK(r.header("splitsdkmachineip").empty() && r.header("splitsdkmachinename").empty());
        if (r.raw_path.rfind("/api/memberships/", 0) == 0) CHECK_EQ(r.raw_path, "/api/memberships/" + encoded);
    }
    std::size_t impressions = 0;
    for (const auto& r : backend.server->Requests("/api/testImpressions/bulk")) {
        for (const auto& f : Json::parse(r.body)) {
            for (const auto& i : f["i"]) {
                CHECK_EQ(i["k"].get<std::string>(), key);
                ++impressions;
            }
        }
    }
    CHECK(impressions > 0);
    for (const auto& r : backend.server->Requests("/api/events/bulk")) {
        for (const auto& e : Json::parse(r.body)) CHECK_EQ(e["key"].get<std::string>(), key);
    }
}

SPLIT_TEST(device_factories_are_isolated_per_key) {
    DeviceBackend backend;
    backend.set("alice", MembershipsBody({"s1"}, {}));
    backend.set("bob", MembershipsBody({}, {"L1"}));
    auto logs = std::make_shared<Logs>();
    auto alice = MakeDeviceFactory("device-sdk-key", MakeDeviceConfig(backend, "alice", logs));
    auto bob = MakeDeviceFactory("device-sdk-key", MakeDeviceConfig(backend, "bob", logs));
    split_test::AwaitReady(alice, 10s);
    split_test::AwaitReady(bob, 10s);
    CHECK_EQ(alice.client().GetTreatment("seg"), "on");
    CHECK_EQ(alice.client().GetTreatment("large"), "off");
    CHECK_EQ(bob.client().GetTreatment("seg"), "off");
    CHECK_EQ(bob.client().GetTreatment("large"), "on");
    alice.Destroy();
    bob.Destroy();
}

SPLIT_TEST(device_rejects_unsupported_configurations) {
    DeviceBackend backend;
    auto logs = std::make_shared<Logs>();
    const auto rejected = [&](const std::string& sdk_key, const DeviceConfig& config) {
        try {
            split::client_side::SplitFactory factory(sdk_key, config.key, config.config);
        } catch (const split::SdkError&) {
            return true;
        }
        return false;
    };
    CHECK(rejected("localhost", MakeDeviceConfig(backend, "dev", logs)));
    // client_side::Config has no redis or storage_wrapper to reject: the type does not offer them.
    CHECK(rejected("device-sdk-key", MakeDeviceConfig(backend, "", logs)));
    CHECK(rejected("device-sdk-key", MakeDeviceConfig(backend, std::string(251, 'k'), logs)));
    auto zero = MakeDeviceConfig(backend, "dev", logs);
    zero.config.set_device_max_response_bytes(0);
    CHECK(rejected("device-sdk-key", zero));
    CHECK(backend.MembershipRequests() == 0);
}

namespace {

std::size_t PostedImpressions(const DeviceBackend& backend) {
    std::size_t n = 0;
    for (const auto& r : backend.server->Requests("/api/testImpressions/bulk")) {
        for (const auto& f : Json::parse(r.body)) n += f["i"].size();
    }
    return n;
}

std::size_t PostedEvents(const DeviceBackend& backend) {
    std::size_t n = 0;
    for (const auto& r : backend.server->Requests("/api/events/bulk")) n += Json::parse(r.body).size();
    return n;
}

DeviceConfig QuietDeviceConfig(const DeviceBackend& backend, const std::string& key,
                               const std::shared_ptr<Logs>& logs) {
    // Periodic delivery is far away, so only Flush() and Destroy() send.
    auto config = MakeDeviceConfig(backend, key, logs);
    config.config.set_impressions_refresh_rate(std::chrono::minutes(10));
    config.config.set_events_push_rate(std::chrono::minutes(10));
    return config;
}

}  // namespace

SPLIT_TEST(flush_sends_queued_data_and_keeps_the_sdk_running) {
    DeviceBackend backend;
    backend.set("dev", MembershipsBody({"s1"}, {}));
    auto logs = std::make_shared<Logs>();
    auto factory = MakeDeviceFactory("device-sdk-key", QuietDeviceConfig(backend, "dev", logs));
    split_test::AwaitReady(factory, 10s);
    auto client = factory.client();
    CHECK_EQ(client.GetTreatment("seg"), "on");
    CHECK(client.Track("user", "checkout"));
    CHECK_EQ(PostedImpressions(backend), std::size_t(0));
    CHECK_EQ(PostedEvents(backend), std::size_t(0));
    CHECK(client.Flush(10s));
    CHECK_EQ(PostedImpressions(backend), std::size_t(1));
    CHECK_EQ(PostedEvents(backend), std::size_t(1));
    // The SDK is still usable and a second flush sends only what is new.
    CHECK(factory.IsReady());
    CHECK(client.Flush(10s));
    CHECK_EQ(PostedImpressions(backend), std::size_t(1));
    CHECK_EQ(client.GetTreatment("seg"), "on");
    CHECK(client.Flush(10s));
    CHECK_EQ(PostedImpressions(backend), std::size_t(2));
    factory.Destroy();
    CHECK(!client.Flush(1s));
}

// The periodic delivery thread takes a batch off the queue before it posts it. A Flush() that finds the
// queue empty because that thread holds the batch must wait for the post, or the caller (who may be about
// to power the device off) is told "delivered" while the data is still in flight.
SPLIT_TEST(flush_waits_for_a_send_the_delivery_thread_already_has_in_flight) {
    DeviceBackend backend;
    backend.set("dev", MembershipsBody({"s1"}, {}));
    backend.hold_impressions = true;
    auto logs = std::make_shared<Logs>();
    auto config = MakeDeviceConfig(backend, "dev", logs);
    config.config.set_impressions_refresh_rate(50ms);  // the delivery thread sends on its own
    config.config.set_events_push_rate(std::chrono::minutes(10));
    auto factory = MakeDeviceFactory("device-sdk-key", config);
    split_test::AwaitReady(factory, 10s);
    auto client = factory.client();
    CHECK_EQ(client.GetTreatment("seg"), "on");
    // The delivery thread now holds the one impression and its post is open at the server.
    CHECK(WaitUntil([&] { return backend.server->Requests("/api/testImpressions/bulk").size() == 1; }));

    std::atomic<bool> flush_returned{false};
    std::atomic<bool> flush_result{false};
    std::thread flusher([&] {
        flush_result = client.Flush(8s);
        flush_returned = true;
    });
    std::this_thread::sleep_for(300ms);
    CHECK(!flush_returned);  // the post has not completed, so nothing is delivered yet
    backend.release_impressions = true;
    flusher.join();
    CHECK(flush_returned);
    CHECK(flush_result);
    factory.Destroy();
}

// A busy application keeps queueing impressions while it flushes. Flush sends what was queued when it was
// called, not whatever keeps arriving: chasing the queue until it is empty never ends under constant load, so
// the caller would wait for the whole timeout and be told the delivery failed. The load here does not depend on
// how fast the machine is: every post takes 150 ms and a new impression arrives every 5 ms, so there are always
// about 30 more in the queue when a post returns.
SPLIT_TEST(flush_does_not_chase_data_queued_while_it_runs) {
    DeviceBackend backend;
    backend.set("dev", MembershipsBody({"s1"}, {}));
    auto logs = std::make_shared<Logs>();
    auto factory = MakeDeviceFactory("device-sdk-key", QuietDeviceConfig(backend, "dev", logs));
    split_test::AwaitReady(factory, 10s);
    auto client = factory.client();
    for (int i = 0; i < 20; ++i) client.GetTreatment("seg");
    backend.slow_posts_ms = 150;
    std::atomic<bool> stop{false};
    std::thread busy([&] {
        while (!stop) {
            client.GetTreatment("seg");
            std::this_thread::sleep_for(5ms);
        }
    });
    const auto start = std::chrono::steady_clock::now();
    const bool delivered = client.Flush(3s);
    const auto took = std::chrono::steady_clock::now() - start;
    stop = true;
    busy.join();
    CHECK(delivered);
    CHECK(took < 1500ms);
    CHECK(PostedImpressions(backend) >= std::size_t(20));
    backend.slow_posts_ms = 0;
    factory.Destroy();
}

// Flush(timeout) is a promise to the caller about how long it blocks. The config's own connect and
// read timeouts are 5 s here, so a service that never answers must still be given up on at 500 ms.
SPLIT_TEST(flush_returns_at_its_deadline_when_the_service_does_not_answer) {
    DeviceBackend backend;
    backend.set("dev", MembershipsBody({"s1"}, {}));
    auto logs = std::make_shared<Logs>();
    auto factory = MakeDeviceFactory("device-sdk-key", QuietDeviceConfig(backend, "dev", logs));
    split_test::AwaitReady(factory, 10s);
    auto client = factory.client();
    CHECK_EQ(client.GetTreatment("seg"), "on");
    CHECK(client.Track("user", "checkout"));
    backend.hold_impressions = true;
    backend.hold_events = true;

    const auto start = std::chrono::steady_clock::now();
    CHECK(!client.Flush(500ms));
    const auto took = std::chrono::steady_clock::now() - start;
    CHECK(took >= 450ms);
    CHECK(took < 1500ms);

    // Nothing was lost: once the service answers, the next flush delivers both.
    backend.hold_impressions = false;
    backend.hold_events = false;
    backend.release_impressions = true;
    const std::size_t impressions_before = backend.server->Requests("/api/testImpressions/bulk").size();
    const std::size_t events_before = backend.server->Requests("/api/events/bulk").size();
    CHECK(client.Flush(5s));
    CHECK(backend.server->Requests("/api/testImpressions/bulk").size() > impressions_before);
    CHECK(backend.server->Requests("/api/events/bulk").size() > events_before);
    CHECK(client.Flush(5s));
    factory.Destroy();
}

// Impressions and events are sent side by side: with each post answered a second late, a sequential
// flush needs two seconds and one that runs them together needs one.
SPLIT_TEST(flush_sends_the_kinds_at_the_same_time) {
    DeviceBackend backend;
    backend.set("dev", MembershipsBody({"s1"}, {}));
    auto logs = std::make_shared<Logs>();
    auto factory = MakeDeviceFactory("device-sdk-key", QuietDeviceConfig(backend, "dev", logs));
    split_test::AwaitReady(factory, 10s);
    auto client = factory.client();
    CHECK_EQ(client.GetTreatment("seg"), "on");
    CHECK(client.Track("user", "checkout"));
    backend.slow_posts_ms = 1000;

    const auto start = std::chrono::steady_clock::now();
    CHECK(client.Flush(10s));
    const auto took = std::chrono::steady_clock::now() - start;
    CHECK(took >= 950ms);
    CHECK(took < 1800ms);
    CHECK_EQ(PostedImpressions(backend), std::size_t(1));
    CHECK_EQ(PostedEvents(backend), std::size_t(1));
    factory.Destroy();
}

// The delivery thread is in the middle of a post that the service is not answering. A Flush that has
// to wait for that post must stop waiting at its own deadline, not at the post's timeout.
SPLIT_TEST(flush_stops_waiting_for_an_in_flight_send_at_its_deadline) {
    DeviceBackend backend;
    backend.set("dev", MembershipsBody({"s1"}, {}));
    backend.hold_impressions = true;
    auto logs = std::make_shared<Logs>();
    auto config = MakeDeviceConfig(backend, "dev", logs);
    config.config.set_impressions_refresh_rate(50ms);
    config.config.set_events_push_rate(std::chrono::minutes(10));
    auto factory = MakeDeviceFactory("device-sdk-key", config);
    split_test::AwaitReady(factory, 10s);
    auto client = factory.client();
    CHECK_EQ(client.GetTreatment("seg"), "on");
    CHECK(WaitUntil([&] { return backend.server->Requests("/api/testImpressions/bulk").size() == 1; }));

    const auto start = std::chrono::steady_clock::now();
    CHECK(!client.Flush(400ms));
    const auto took = std::chrono::steady_clock::now() - start;
    CHECK(took < 1500ms);

    backend.release_impressions = true;
    CHECK(client.Flush(5s));
    factory.Destroy();
}

SPLIT_TEST(user_consent_declined_records_nothing_and_the_listener_hears_nothing) {
    DeviceBackend backend;
    backend.set("dev", MembershipsBody({"s1"}, {}));
    auto logs = std::make_shared<Logs>();
    std::atomic<int> listened{0};
    auto config = QuietDeviceConfig(backend, "dev", logs);
    config.config.set_user_consent(split::UserConsent::kDeclined);
    config.config.set_impression_listener([&](const split::ImpressionData&) { ++listened; });
    auto factory = MakeDeviceFactory("device-sdk-key", config);
    split_test::AwaitReady(factory, 10s);
    CHECK(factory.user_consent() == split::UserConsent::kDeclined);
    auto client = factory.client();
    CHECK_EQ(client.GetTreatment("seg"), "on");
    CHECK(!client.Track("user", "checkout"));
    CHECK(client.Flush(5s));
    CHECK_EQ(PostedImpressions(backend), std::size_t(0));
    CHECK_EQ(PostedEvents(backend), std::size_t(0));
    // Granting consent starts recording from then on; nothing recorded earlier appears.
    factory.SetUserConsent(split::UserConsent::kGranted);
    CHECK_EQ(client.GetTreatment("seg"), "on");
    CHECK(client.Flush(5s));
    CHECK_EQ(PostedImpressions(backend), std::size_t(1));
    CHECK_EQ(PostedEvents(backend), std::size_t(0));
    // The listener heard only the impression made after granting (it is delivered in order, so the
    // declined one would have arrived first).
    CHECK(WaitUntil([&] { return listened.load() >= 1; }));
    CHECK_EQ(listened.load(), 1);
    factory.Destroy();
}

SPLIT_TEST(user_consent_unknown_queues_until_granted_and_declined_discards) {
    DeviceBackend backend;
    backend.set("dev", MembershipsBody({"s1"}, {}));
    auto logs = std::make_shared<Logs>();
    auto config = QuietDeviceConfig(backend, "dev", logs);
    config.config.set_user_consent(split::UserConsent::kUnknown);
    auto factory = MakeDeviceFactory("device-sdk-key", config);
    split_test::AwaitReady(factory, 10s);
    auto client = factory.client();
    CHECK_EQ(client.GetTreatment("seg"), "on");
    CHECK(client.Track("user", "checkout"));
    // Data is waiting and may not be sent, so a flush reports it as not delivered.
    CHECK(!client.Flush(2s));
    CHECK_EQ(PostedImpressions(backend), std::size_t(0));
    CHECK_EQ(PostedEvents(backend), std::size_t(0));
    factory.SetUserConsent(split::UserConsent::kGranted);
    CHECK(WaitUntil([&] { return PostedImpressions(backend) == 1 && PostedEvents(backend) == 1; }, 1000) ||
          (client.Flush(5s) && PostedImpressions(backend) == 1 && PostedEvents(backend) == 1));

    // Granted cannot go back to Unknown: the call is ignored with a warning and data keeps flowing.
    factory.SetUserConsent(split::UserConsent::kUnknown);
    CHECK(factory.user_consent() == split::UserConsent::kGranted);
    CHECK(logs->Contains("cannot go back to UNKNOWN"));
    CHECK_EQ(client.GetTreatment("seg"), "on");
    CHECK(client.Track("user", "checkout"));
    CHECK(client.Flush(5s));
    CHECK_EQ(PostedEvents(backend), std::size_t(2));

    // Declined cannot go back to Unknown either; Declined then Granted records from then on.
    factory.SetUserConsent(split::UserConsent::kDeclined);
    factory.SetUserConsent(split::UserConsent::kUnknown);
    CHECK(factory.user_consent() == split::UserConsent::kDeclined);
    CHECK(!client.Track("user", "checkout"));
    factory.SetUserConsent(split::UserConsent::kGranted);
    CHECK(client.Flush(5s));
    CHECK_EQ(PostedEvents(backend), std::size_t(2));
    factory.Destroy();
}

SPLIT_TEST(pins_apply_to_exact_and_single_label_wildcard_hosts) {
    using split::runtime::PinsForUrl;
    split::runtime::TlsConfig tls;
    CHECK(!PinsForUrl(tls, "https://sdk.split.io/api/splitChanges").matched);
    tls.pinned_public_keys["sdk.split.io"] = {"sha256//AAAA", "sha256//BBBB"};
    tls.pinned_public_keys["*.example.com"] = {"sha256//CCCC"};
    CHECK(!split::runtime::PinConfigProblem(tls));
    CHECK_EQ(PinsForUrl(tls, "https://sdk.split.io/api/x?y=1").pins, "sha256//AAAA;sha256//BBBB");
    CHECK_EQ(PinsForUrl(tls, "https://SDK.split.io:443/api").pins, "sha256//AAAA;sha256//BBBB");
    CHECK_EQ(PinsForUrl(tls, "https://user:pw@sdk.split.io/api").pins, "sha256//AAAA;sha256//BBBB");
    CHECK(!PinsForUrl(tls, "https://events.split.io/api").matched);
    CHECK_EQ(PinsForUrl(tls, "https://a.example.com/").pins, "sha256//CCCC");
    CHECK(!PinsForUrl(tls, "https://a.b.example.com/").matched);
    CHECK(!PinsForUrl(tls, "https://example.com/").matched);
    CHECK(!PinsForUrl(tls, "not a url").matched);

    // A fully qualified host name (trailing dot) is the same host.
    CHECK_EQ(PinsForUrl(tls, "https://sdk.split.io./api").pins, "sha256//AAAA;sha256//BBBB");
    CHECK_EQ(PinsForUrl(tls, "https://A.Example.com.:8443/").pins, "sha256//CCCC");
    tls.pinned_public_keys["fqdn.split.io."] = {"sha256//DDDD"};
    CHECK_EQ(PinsForUrl(tls, "https://fqdn.split.io/").pins, "sha256//DDDD");
    CHECK_EQ(PinsForUrl(tls, "https://fqdn.split.io./").pins, "sha256//DDDD");
}

SPLIT_TEST(unusable_pins_are_reported_and_never_leave_a_matching_host_unpinned) {
    using split::runtime::PinConfigProblem;
    using split::runtime::PinsForUrl;
    const auto problem = [](const std::vector<std::string>& pins) {
        split::runtime::TlsConfig tls;
        tls.pinned_public_keys["sdk.split.io"] = pins;
        return PinConfigProblem(tls);
    };
    CHECK(!problem({"sha256//AAAA"}));
    CHECK(problem({}).has_value());
    CHECK(problem({""}).has_value());
    CHECK(problem({"sha256//AAAA", ""}).has_value());
    const auto semicolon = problem({"sha256//AAAA;sha256//BBBB"});
    CHECK(semicolon.has_value());
    CHECK(semicolon->find("sdk.split.io") != std::string::npos);
    CHECK(semicolon->find("sha256//AAAA;sha256//BBBB") != std::string::npos);

    // Matched but nothing usable: distinguishable from "no pattern matched".
    split::runtime::TlsConfig tls;
    tls.pinned_public_keys["sdk.split.io"] = {"", "a;b"};
    const auto lookup = PinsForUrl(tls, "https://sdk.split.io/api");
    CHECK(lookup.matched);
    CHECK(lookup.pins.empty());
    tls.pinned_public_keys["sdk.split.io"] = {};
    CHECK(PinsForUrl(tls, "https://sdk.split.io/api").matched);
    CHECK(!PinsForUrl(tls, "https://events.split.io/api").matched);
}

#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>

#include "client_side/cache.hpp"

namespace {

// A fresh directory, removed when the test ends.
struct TempDir {
    std::filesystem::path path;
    TempDir() {
        static std::atomic<int> counter{0};
        std::random_device random;
        path = std::filesystem::temp_directory_path() /
               ("split-cache-test-" + std::to_string(random()) + "-" + std::to_string(counter++));
        std::filesystem::remove_all(path);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    std::string Str() const { return path.string(); }
    // The single cache file, or empty.
    std::filesystem::path File() const {
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(path, ec)) {
            if (entry.path().extension() == ".json") return entry.path();
        }
        return {};
    }
};

std::string ReadAll(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

void WriteAll(const std::filesystem::path& p, const std::string& body) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out << body;
}

DeviceConfig CachedConfig(const DeviceBackend& backend, const std::string& key, const std::shared_ptr<Logs>& logs,
                          const TempDir& dir) {
    auto config = MakeDeviceConfig(backend, key, logs);
    config.config.set_device_cache_directory(dir.Str());
    return config;
}

// Runs one factory to ready, so the cache file is written on destroy.
void PrimeCache(const DeviceBackend& backend, const std::string& key, const std::shared_ptr<Logs>& logs,
                const TempDir& dir) {
    auto factory = MakeDeviceFactory("device-sdk-key", CachedConfig(backend, key, logs, dir));
    split_test::AwaitReady(factory, 10s);
    factory.Destroy();
}

}  // namespace

SPLIT_TEST(device_cache_serves_the_next_start_before_the_network_is_ready) {
    TempDir dir;
    DeviceBackend backend;
    backend.set("dev", MembershipsBody({"s1"}, {}));
    auto logs = std::make_shared<Logs>();
    PrimeCache(backend, "dev", logs, dir);
    const auto file = dir.File();
    CHECK(!file.empty());
    // The file never contains the keys.
    const std::string stored = ReadAll(file);
    CHECK(stored.find("dev\"") == std::string::npos);
    CHECK(stored.find("device-sdk-key") == std::string::npos);
    CHECK(stored.find("\"seg\"") != std::string::npos);
#ifndef _WIN32
    CHECK(std::filesystem::status(file).permissions() ==
          (std::filesystem::perms::owner_read | std::filesystem::perms::owner_write));
#endif

    // Memberships are down, so the SDK cannot get ready; the cache still answers.
    backend.fail = true;
    std::atomic<int> from_cache{0};
    std::atomic<int> ready{0};
    auto factory = MakeDeviceFactory("device-sdk-key", CachedConfig(backend, "dev", logs, dir));
    factory.client().On(split::SdkEvent::kSdkReadyFromCache,
                        [&](split::SdkEvent, const split::EventMetadata*) { ++from_cache; });
    factory.client().On(split::SdkEvent::kSdkReady, [&](split::SdkEvent, const split::EventMetadata*) { ++ready; });
    CHECK(WaitUntil([&] { return from_cache.load() == 1; }));
    CHECK(!factory.IsReady());
    CHECK(factory.status().ready_from_cache);
    CHECK_EQ(ready.load(), 0);
    auto client = factory.client();
    CHECK_EQ(client.GetTreatment("seg"), "on");
    CHECK_EQ(client.GetTreatment("other_seg"), "off");
    CHECK_EQ(client.GetTreatment("large"), "off");
    CHECK_EQ(client.GetTreatment("missing"), "control");
    backend.fail = false;
    split_test::AwaitReady(factory, 15s);
    CHECK(WaitUntil([&] { return ready.load() == 1; }));
    CHECK_EQ(from_cache.load(), 1);
    factory.Destroy();
}

SPLIT_TEST(device_cache_client_is_not_ready_until_sdk_ready_even_though_it_evaluates_from_the_cache) {
    TempDir dir;
    DeviceBackend backend;
    backend.set("dev", MembershipsBody({"s1"}, {}));
    auto logs = std::make_shared<Logs>();
    PrimeCache(backend, "dev", logs, dir);

    backend.fail = true;
    std::atomic<int> from_cache{0};
    auto factory = MakeDeviceFactory("device-sdk-key", CachedConfig(backend, "dev", logs, dir));
    auto client = factory.client();
    client.On(split::SdkEvent::kSdkReadyFromCache, [&](split::SdkEvent, const split::EventMetadata*) { ++from_cache; });
    CHECK(WaitUntil([&] { return from_cache.load() == 1; }));
    // The cache answers evaluations, but the key is not ready: IsReady agrees with BlockUntilReady and with the
    // factory-wide IsReady, and no SDK_READY has fired.
    CHECK_EQ(client.GetTreatment("seg"), "on");
    CHECK(!client.IsReady());
    CHECK(!factory.IsReady());
    CHECK(!split_test::Ready(client, 100ms));
    CHECK(!client.IsReady());

    backend.fail = false;
    CHECK(split_test::Ready(client, 15s));
    CHECK(client.IsReady());
    CHECK(factory.IsReady());
    factory.Destroy();
}

namespace {

// What a handler of the two readiness events heard.
struct ReadyHeard {
    std::mutex mutex;
    std::map<split::SdkEvent, split::EventMetadata> metadata;
    std::vector<split::SdkEvent> order;
    bool null_metadata = false;

    split::EventHandler Handler() {
        return [this](split::SdkEvent event, const split::EventMetadata* meta) {
            std::lock_guard<std::mutex> lock(mutex);
            order.push_back(event);
            if (meta == nullptr) {
                null_metadata = true;
                return;
            }
            metadata[event] = *meta;
        };
    }
    bool Has(split::SdkEvent event) {
        std::lock_guard<std::mutex> lock(mutex);
        return metadata.count(event) > 0;
    }
    split::EventMetadata Get(split::SdkEvent event) {
        std::lock_guard<std::mutex> lock(mutex);
        return metadata[event];
    }
};

std::int64_t NowEpochMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

}  // namespace

SPLIT_TEST(device_cache_ready_events_carry_the_initial_cache_load_and_last_update_metadata) {
    TempDir dir;
    DeviceBackend backend;
    backend.set("dev", MembershipsBody({"s1"}, {}));
    backend.set("other", MembershipsBody({}, {}));
    auto logs = std::make_shared<Logs>();

    // First run: no cache. The cache event fires with readiness and both say it was the initial load.
    {
        ReadyHeard cold;
        auto factory = MakeDeviceFactory("device-sdk-key", CachedConfig(backend, "dev", logs, dir));
        factory.client().On(split::SdkEvent::kSdkReadyFromCache, cold.Handler());
        factory.client().On(split::SdkEvent::kSdkReady, cold.Handler());
        CHECK(split_test::Ready(factory.client(), 10s));
        CHECK(WaitUntil(
            [&] { return cold.Has(split::SdkEvent::kSdkReady) && cold.Has(split::SdkEvent::kSdkReadyFromCache); }));
        for (const auto event : {split::SdkEvent::kSdkReadyFromCache, split::SdkEvent::kSdkReady}) {
            const auto meta = cold.Get(event);
            CHECK(meta.initial_cache_load);
            CHECK(!meta.last_update_timestamp.has_value());
        }
        CHECK(!cold.null_metadata);
        factory.Destroy();
    }

    // Second run: the cache exists. Both events say it was not the initial load and give when the cache was written.
    const std::int64_t before = NowEpochMs();
    backend.fail = true;
    auto factory = MakeDeviceFactory("device-sdk-key", CachedConfig(backend, "dev", logs, dir));
    ReadyHeard warm;
    factory.client().On(split::SdkEvent::kSdkReadyFromCache, warm.Handler());
    factory.client().On(split::SdkEvent::kSdkReady, warm.Handler());
    CHECK(WaitUntil([&] { return warm.Has(split::SdkEvent::kSdkReadyFromCache); }));
    CHECK(!warm.Has(split::SdkEvent::kSdkReady));
    {
        const auto meta = warm.Get(split::SdkEvent::kSdkReadyFromCache);
        CHECK(!meta.initial_cache_load);
        CHECK(meta.last_update_timestamp.has_value());
        if (meta.last_update_timestamp) {
            CHECK(*meta.last_update_timestamp > 0);
            CHECK(*meta.last_update_timestamp <= before);
        }
    }
    backend.fail = false;
    CHECK(split_test::Ready(factory.client(), 15s));
    CHECK(WaitUntil([&] { return warm.Has(split::SdkEvent::kSdkReady); }));
    const auto ready = warm.Get(split::SdkEvent::kSdkReady);
    CHECK(!ready.initial_cache_load);
    CHECK(ready.last_update_timestamp == warm.Get(split::SdkEvent::kSdkReadyFromCache).last_update_timestamp);

    // A late handler gets the same metadata in its replay.
    ReadyHeard late;
    factory.client().On(split::SdkEvent::kSdkReady, late.Handler());
    CHECK(WaitUntil([&] { return late.Has(split::SdkEvent::kSdkReady); }));
    CHECK(late.Get(split::SdkEvent::kSdkReady).last_update_timestamp == ready.last_update_timestamp);

    // Only the first key is cached: another key reports an initial load with no timestamp.
    auto other = factory.client("other");
    ReadyHeard other_heard;
    other.On(split::SdkEvent::kSdkReady, other_heard.Handler());
    other.On(split::SdkEvent::kSdkReadyFromCache, other_heard.Handler());
    CHECK(split_test::Ready(other, 10s));
    CHECK(WaitUntil([&] {
        return other_heard.Has(split::SdkEvent::kSdkReady) && other_heard.Has(split::SdkEvent::kSdkReadyFromCache);
    }));
    for (const auto event : {split::SdkEvent::kSdkReadyFromCache, split::SdkEvent::kSdkReady}) {
        CHECK(other_heard.Get(event).initial_cache_load);
        CHECK(!other_heard.Get(event).last_update_timestamp.has_value());
    }
    factory.Destroy();
}

SPLIT_TEST(device_cache_event_fires_with_ready_when_there_is_no_cache) {
    TempDir dir;
    DeviceBackend backend;
    backend.set("dev", MembershipsBody({"s1"}, {}));
    auto logs = std::make_shared<Logs>();
    std::mutex mutex;
    std::vector<std::string> order;
    auto factory = MakeDeviceFactory("device-sdk-key", CachedConfig(backend, "dev", logs, dir));
    factory.client().On(split::SdkEvent::kSdkReadyFromCache, [&](split::SdkEvent, const split::EventMetadata*) {
        std::lock_guard<std::mutex> lock(mutex);
        order.push_back("cache");
    });
    factory.client().On(split::SdkEvent::kSdkReady, [&](split::SdkEvent, const split::EventMetadata*) {
        std::lock_guard<std::mutex> lock(mutex);
        order.push_back("ready");
    });
    split_test::AwaitReady(factory, 10s);
    CHECK(WaitUntil([&] {
        std::lock_guard<std::mutex> lock(mutex);
        return order.size() == 2;
    }));
    CHECK(!factory.status().ready_from_cache);
    CHECK((order == std::vector<std::string>{"cache", "ready"}));
    factory.Destroy();
}

SPLIT_TEST(device_cache_is_ignored_for_another_key_expiry_and_damage) {
    TempDir dir;
    DeviceBackend backend;
    backend.set("dev", MembershipsBody({"s1"}, {}));
    backend.set("other", MembershipsBody({}, {}));
    auto logs = std::make_shared<Logs>();
    PrimeCache(backend, "dev", logs, dir);
    const auto file = dir.File();
    CHECK(!file.empty());
    const std::string original = ReadAll(file);
    backend.fail = true;

    // Another device key reads a different file, so it finds nothing.
    {
        auto factory = MakeDeviceFactory("device-sdk-key", CachedConfig(backend, "other", logs, dir));
        std::this_thread::sleep_for(300ms);
        CHECK(!factory.status().ready_from_cache);
        CHECK_EQ(factory.client().GetTreatment("seg"), "control");
        factory.Destroy();
    }
    // The SDK key is part of the identity as well.
    {
        auto factory = MakeDeviceFactory("another-sdk-key", CachedConfig(backend, "dev", logs, dir));
        std::this_thread::sleep_for(300ms);
        CHECK(!factory.status().ready_from_cache);
        factory.Destroy();
    }
    // Expired.
    {
        Json doc = Json::parse(original);
        doc["saved"] = std::int64_t(1000);
        WriteAll(file, doc.dump());
        auto factory = MakeDeviceFactory("device-sdk-key", CachedConfig(backend, "dev", logs, dir));
        std::this_thread::sleep_for(300ms);
        CHECK(!factory.status().ready_from_cache);
        factory.Destroy();
    }
    // Damaged, truncated and wrong-format files.
    for (const std::string& body : {std::string("not json"), original.substr(0, original.size() / 2), std::string("{}"),
                                    std::string("[]"), std::string()}) {
        WriteAll(file, body);
        auto factory = MakeDeviceFactory("device-sdk-key", CachedConfig(backend, "dev", logs, dir));
        std::this_thread::sleep_for(200ms);
        CHECK(!factory.status().ready_from_cache);
        CHECK_EQ(factory.client().GetTreatment("seg"), "control");
        factory.Destroy();
    }
    // A good file is accepted again.
    WriteAll(file, original);
    auto factory = MakeDeviceFactory("device-sdk-key", CachedConfig(backend, "dev", logs, dir));
    CHECK(WaitUntil([&] { return factory.status().ready_from_cache; }));
    factory.Destroy();
}

SPLIT_TEST(device_cache_clear_on_init_discards_it_once_a_day_and_expiry_has_a_minimum) {
    TempDir dir;
    DeviceBackend backend;
    backend.set("dev", MembershipsBody({"s1"}, {}));
    auto logs = std::make_shared<Logs>();
    PrimeCache(backend, "dev", logs, dir);
    backend.fail = true;
    auto config = CachedConfig(backend, "dev", logs, dir);
    config.config.set_device_cache_clear_on_init(true);
    config.config.set_device_cache_expiration(std::chrono::hours(1));  // raised to the one-day minimum
    {
        // Never cleared before: discarded.
        auto factory = MakeDeviceFactory("device-sdk-key", config);
        std::this_thread::sleep_for(300ms);
        CHECK(!factory.status().ready_from_cache);
        backend.fail = false;
        split_test::AwaitReady(factory, 15s);
        factory.Destroy();  // writes a file stamped as cleared now
    }
    backend.fail = true;
    {
        // Cleared less than a day ago: kept. The 1 hour expiry was raised to a day, so a file
        // saved moments ago is valid.
        auto factory = MakeDeviceFactory("device-sdk-key", config);
        CHECK(WaitUntil([&] { return factory.status().ready_from_cache; }));
        factory.Destroy();
    }
}

SPLIT_TEST(device_cache_unit_records_deletions_and_clears) {
    using namespace split::runtime;
    TempDir dir;
    CacheConfig config;
    config.directory = dir.Str();
    config.prefix = "app/1";  // unsafe characters are dropped
    DeviceCache cache(config, {"sdk", "dev", ""}, Logger{});
    CHECK(cache.path().find("app1-split-cache-") != std::string::npos);
    CHECK(!cache.Load(1'000'000).has_value());

    SplitChanges page;
    page.ff.d = {Json{{"name", "a"}, {"status", "ACTIVE"}}, Json{{"name", "b"}, {"status", "ACTIVE"}}};
    page.ff.t = 5;
    page.rbs.d = {Json{{"name", "r"}, {"status", "ACTIVE"}}};
    page.rbs.t = 2;
    cache.RecordFlags(page, false);
    cache.SaveIfDue(true, 1'000'000);  // no memberships yet: nothing written
    CHECK(!std::filesystem::exists(cache.path()));
    MembershipState m;
    m.segments = {"s1"};
    m.segments_change_number = 9;
    cache.RecordMemberships(m);
    cache.SaveIfDue(false, 1'000'000);
    CHECK(std::filesystem::exists(cache.path()));

    // An archived flag disappears; a later save is throttled unless forced.
    SplitChanges next;
    next.ff.d = {Json{{"name", "a"}, {"status", "ARCHIVED"}}};
    next.ff.t = 6;
    next.rbs.t = 2;
    cache.RecordFlags(next, false);
    cache.SaveIfDue(false, 1'001'000);
    {
        DeviceCache reader(config, {"sdk", "dev", ""}, Logger{});
        const auto loaded = reader.Load(1'002'000);
        CHECK(loaded.has_value());
        CHECK_EQ(loaded->flags.size(), std::size_t(2));  // still the first save
        CHECK_EQ(loaded->flags_till, std::int64_t(5));
    }
    cache.SaveIfDue(true, 1'002'000);
    DeviceCache reader(config, {"sdk", "dev", ""}, Logger{});
    const auto loaded = reader.Load(1'003'000);
    CHECK(loaded.has_value());
    CHECK_EQ(loaded->flags.size(), std::size_t(1));
    CHECK_EQ(loaded->flags[0]["name"].get<std::string>(), "b");
    CHECK_EQ(loaded->flags_till, std::int64_t(6));
    CHECK_EQ(loaded->rule_based_segments.size(), std::size_t(1));
    CHECK((loaded->memberships.segments == NameSet{"s1"}));
    CHECK(loaded->memberships.segments_change_number == std::optional<std::int64_t>(9));
    CHECK(!loaded->memberships.large_segments_change_number);

    // A clearing page replaces everything.
    SplitChanges reset;
    reset.ff.d = {Json{{"name", "z"}, {"status", "ACTIVE"}}};
    reset.ff.t = 1;
    reset.rbs.t = 1;
    cache.RecordFlags(reset, true);
    cache.SaveIfDue(true, 1'004'000);
    DeviceCache after(config, {"sdk", "dev", ""}, Logger{});
    const auto cleared = after.Load(1'005'000);
    CHECK(cleared.has_value());
    CHECK_EQ(cleared->flags.size(), std::size_t(1));
    CHECK_EQ(cleared->flags[0]["name"].get<std::string>(), "z");
    CHECK(cleared->rule_based_segments.empty());
    // Expiry: older than the configured time (240 h by default).
    DeviceCache late(config, {"sdk", "dev", ""}, Logger{});
    CHECK(!late.Load(1'004'000 + 241LL * 3600 * 1000).has_value());
}

// The cache lives 10 days by default (240 h): a file just inside that age loads, one just past it is
// ignored, and so is one stamped in the future. A shorter configured expiry is raised to one day.
SPLIT_TEST(device_cache_expires_after_ten_days_by_default_and_never_below_one_day) {
    using namespace split::runtime;
    constexpr std::int64_t kHourMs = 3600LL * 1000;
    constexpr std::int64_t kSavedAt = 1'000'000'000LL;
    TempDir dir;
    CacheConfig config;
    config.directory = dir.Str();
    CHECK(config.expiration == std::chrono::hours(240));
    {
        DeviceCache writer(config, {"sdk", "dev", ""}, Logger{});
        SplitChanges page;
        page.ff.d = {Json{{"name", "a"}, {"status", "ACTIVE"}}};
        page.ff.t = 5;
        writer.RecordFlags(page, false);
        MembershipState m;
        m.segments = {"s1"};
        writer.RecordMemberships(m);
        writer.SaveIfDue(true, kSavedAt);
    }
    const auto loads = [&](const CacheConfig& c, std::int64_t age_ms) {
        DeviceCache reader(c, {"sdk", "dev", ""}, Logger{});
        return reader.Load(kSavedAt + age_ms).has_value();
    };
    CHECK(loads(config, 0));
    CHECK(loads(config, 239 * kHourMs));
    CHECK(loads(config, 240 * kHourMs));
    CHECK(!loads(config, 240 * kHourMs + 1));
    CHECK(!loads(config, 241 * kHourMs));
    CHECK(!loads(config, -kHourMs));  // saved in the future (the clock moved back)

    CacheConfig short_lived = config;
    short_lived.expiration = std::chrono::hours(1);
    CHECK(loads(short_lived, 23 * kHourMs));
    CHECK(loads(short_lived, 24 * kHourMs));
    CHECK(!loads(short_lived, 25 * kHourMs));
}

// An expiry of hours::max() means "never": converting it to milliseconds must not overflow into a negative
// limit that expires a fresh file.
SPLIT_TEST(device_cache_with_a_huge_expiration_does_not_expire_a_fresh_file) {
    using namespace split::runtime;
    constexpr std::int64_t kSavedAt = 1'000'000'000LL;
    TempDir dir;
    CacheConfig config;
    config.directory = dir.Str();
    config.expiration = std::chrono::hours::max();
    {
        DeviceCache writer(config, {"sdk", "dev", ""}, Logger{});
        SplitChanges page;
        page.ff.d = {Json{{"name", "a"}, {"status", "ACTIVE"}}};
        page.ff.t = 5;
        writer.RecordFlags(page, false);
        MembershipState m;
        m.segments = {"s1"};
        writer.RecordMemberships(m);
        writer.SaveIfDue(true, kSavedAt);
    }
    DeviceCache reader(config, {"sdk", "dev", ""}, Logger{});
    CHECK(reader.Load(kSavedAt + 1000).has_value());
}
