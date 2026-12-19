// The entry points: split::client_side::SplitFactory (one factory, several keys, a client bound to each) and
// split::server_side::SplitFactory, and what they do when they cannot start.

#include <atomic>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "check.hpp"
#include "core/json.hpp"
#include "mock_server.hpp"
#include "split/client_side.hpp"
#include "split/server_side.hpp"

using namespace std::chrono_literals;
using split::core::Json;

namespace {

bool EndsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

template <typename F>
bool WaitUntil(F ready, std::chrono::milliseconds limit = 10s) {
    const auto give_up = std::chrono::steady_clock::now() + limit;
    while (!ready()) {
        if (std::chrono::steady_clock::now() >= give_up) return false;
        std::this_thread::sleep_for(5ms);
    }
    return true;
}

// "vip": on for the keys in the segment `vip`, off for the others.
Json VipFlag(const std::string& name, std::int64_t change_number = 10) {
    const Json matcher{{"keySelector", {{"trafficType", "user"}}},
                       {"matcherType", "IN_SEGMENT"},
                       {"negate", false},
                       {"userDefinedSegmentMatcherData", {{"segmentName", "vip"}}}};
    return Json{
        {"trafficTypeName", "user"},
        {"name", name},
        {"trafficAllocation", 100},
        {"trafficAllocationSeed", 1},
        {"seed", 1},
        {"status", "ACTIVE"},
        {"killed", false},
        {"defaultTreatment", "off"},
        {"changeNumber", change_number},
        {"algo", 2},
        {"conditions", Json::array({Json{{"conditionType", "ROLLOUT"},
                                         {"matcherGroup", {{"combiner", "AND"}, {"matchers", Json::array({matcher})}}},
                                         {"partitions", Json::array({Json{{"treatment", "on"}, {"size", 100}}})},
                                         {"label", "vip"}}})}};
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

// Flags with one rule, and memberships per key: a key is a vip when it was told to be.
class Backend {
public:
    Backend()
        : server_([this](const split_test::Request& r) -> split_test::Response {
              if (EndsWith(r.path, "/splitChanges")) {
                  const bool first = r.Param("since") == "-1";
                  Json flags = first ? Json::array({VipFlag("vip")}) : Json::array();
                  if (first) {
                      std::lock_guard<std::mutex> lock(mutex_);
                      for (const auto& extra : extra_flags_) flags.push_back(extra);
                  }
                  return {200, Json{{"ff", {{"d", flags}, {"s", first ? -1 : 10}, {"t", 10}}},
                                    {"rbs", {{"d", Json::array()}, {"s", -1}, {"t", -1}}}}
                                   .dump()};
              }
              const std::string prefix = "/api/memberships/";
              if (r.raw_path.rfind(prefix, 0) != 0) return {200, ""};
              const std::string key = r.raw_path.substr(prefix.size());
              std::lock_guard<std::mutex> lock(mutex_);
              const auto delay = delays_.find(key);
              const int wait = delay == delays_.end() ? 0 : delay->second;
              if (missing_.count(key) > 0) return {404, "{}", wait};
              const bool vip = vips_.count(key) > 0;
              return {200, std::string(R"({"ms":{"k":[)") + (vip ? R"({"n":"vip"})" : "") + R"(]},"ls":{"k":[]}})",
                      wait};
          }) {}

    void MakeVip(const std::string& key) {
        std::lock_guard<std::mutex> lock(mutex_);
        vips_.insert(key);
    }
    void Delay(const std::string& key, int ms) {
        std::lock_guard<std::mutex> lock(mutex_);
        delays_[key] = ms;
    }
    void Missing(const std::string& key) {
        std::lock_guard<std::mutex> lock(mutex_);
        missing_.insert(key);
    }
    // Served with "vip" in the first flag page.
    void AddFlag(Json flag) {
        std::lock_guard<std::mutex> lock(mutex_);
        extra_flags_.push_back(std::move(flag));
    }

    split::client_side::Config Config(const std::shared_ptr<Logs>& logs) const {
        split::client_side::Config config;
        config.set_split_proxy(server_.Url());
        config.set_streaming_enabled(false);
        config.set_features_refresh_rate(50ms);
        config.set_segments_refresh_rate(50ms);
        config.set_impressions_mode(split::ImpressionsMode::kDebug);
        config.set_log_level(split::LogLevel::kDebug);  // every line, as before levels existed
        config.set_logger([logs](split::LogLevel, const std::string& message) {
            std::lock_guard<std::mutex> lock(logs->mutex);
            logs->lines.push_back(message);
        });
        return config;
    }

    split_test::MockServer& server() { return server_; }

private:
    std::mutex mutex_;
    std::set<std::string> vips_;
    std::map<std::string, int> delays_;
    std::set<std::string> missing_;
    std::vector<Json> extra_flags_;
    // Declared last: members are destroyed in reverse order, so the server stops its handler threads
    // before the state the handler reads is destroyed.
    split_test::MockServer server_;
};

// "minor": on unless the attribute `age` is at least 18 (a negated GREATER_THAN_OR_EQUAL_TO NUMBER rule).
Json MinorFlag() {
    Json flag = VipFlag("minor");
    flag["conditions"][0]["matcherGroup"]["matchers"] =
        Json::array({Json{{"keySelector", {{"trafficType", "user"}, {"attribute", "age"}}},
                          {"matcherType", "GREATER_THAN_OR_EQUAL_TO"},
                          {"negate", true},
                          {"unaryNumericMatcherData", {{"dataType", "NUMBER"}, {"value", 18}}}}});
    flag["conditions"][0]["label"] = "minor";
    return flag;
}

}  // namespace

SPLIT_TEST(create_never_throws_and_a_failed_factory_does_nothing) {
    auto logs = std::make_shared<Logs>();
    const split::Logger logger = [logs](split::LogLevel, const std::string& message) {
        std::lock_guard<std::mutex> lock(logs->mutex);
        logs->lines.push_back(message);
    };
    split::client_side::Config config;
    config.set_log_level(split::LogLevel::kDebug);  // every line, as before levels existed
    config.set_logger(logger);

    auto client_factory = split::client_side::SplitFactory::Create("", "device-1", config);
    CHECK(logs->Contains("Factory creation failed"));
    CHECK(client_factory.IsDestroyed());
    CHECK(!client_factory.IsReady());
    CHECK(!split_test::Ready(client_factory, 10ms));
    auto client = client_factory.client();
    CHECK_EQ(client.GetTreatment("vip"), "control");
    CHECK(split::detail::DetailsAccess::Get(client, "vip").error ==
          std::optional<split::EvaluationError>(split::EvaluationError::kNotReady));
    CHECK((client.GetTreatments({"a", "b"}) == split::Treatments{{"a", "control"}, {"b", "control"}}));
    CHECK(client.GetTreatmentsByFlagSet("set").empty());
    CHECK(!client.Track("user", "checkout"));
    CHECK(!split_test::Ready(client, 10ms));
    CHECK(!client.IsReady());
    CHECK(!client.Flush(10ms));
    client.On(split::SdkEvent::kSdkReady, [](split::SdkEvent, const split::EventMetadata*) {});
    CHECK_EQ(client_factory.client("other").GetTreatment("vip"), "control");
    CHECK(client_factory.manager().Names().empty());
    CHECK(!client_factory.manager().Split("vip"));
    CHECK(!split_test::Ready(client_factory, 10ms));
    client.Destroy();
    client_factory.Destroy();

    split::server_side::Config server_config;
    server_config.set_log_level(split::LogLevel::kDebug);  // every line, as before levels existed
    server_config.set_logger(logger);
    auto server_factory = split::server_side::SplitFactory::Create("", server_config);
    CHECK(server_factory.IsDestroyed());
    CHECK(!split_test::Ready(server_factory, 10ms));
    auto server_client = server_factory.client();
    CHECK_EQ(server_client.GetTreatment("user-1", "vip"), "control");
    CHECK((server_client.GetTreatments("user-1", {"a"}) == split::Treatments{{"a", "control"}}));
    CHECK(!server_client.Track("user-1", "user", "checkout"));
    server_factory.Destroy();

    // The constructor and TryCreate say why.
    bool constructor_threw = false;
    try {
        split::client_side::SplitFactory("", "device-1", config);
    } catch (const split::SdkError&) {
        constructor_threw = true;
    }
    CHECK(constructor_threw);
    const auto tried = split::server_side::SplitFactory::TryCreate("", server_config);
    CHECK(!tried.ok() && tried.error);
}

// factory.hpp promises "control (or the configured fallback treatment)". A factory that failed to start
// answers with the fallback treatments of its configuration, not with control.
SPLIT_TEST(a_failed_factory_answers_with_the_configured_fallback_treatments) {
    split::client_side::Config config;
    config.set_fallback_treatment("off");
    config.set_flag_fallback_treatment("vip", "on", std::string("{\"a\":1}"));

    auto factory = split::client_side::SplitFactory::Create("", "device-1", config);
    CHECK(factory.IsDestroyed());
    auto client = factory.client();
    CHECK_EQ(client.GetTreatment("vip"), "on");
    CHECK_EQ(client.GetTreatment("other"), "off");
    const auto with_config = client.GetTreatmentWithConfig("vip");
    CHECK(with_config.treatment == "on" && with_config.config == std::optional<std::string>("{\"a\":1}"));
    CHECK((client.GetTreatments({"vip", "other"}) == split::Treatments{{"vip", "on"}, {"other", "off"}}));
    CHECK(split::detail::DetailsAccess::Get(client, "vip").error ==
          std::optional<split::EvaluationError>(split::EvaluationError::kNotReady));
    // A client for another key of the failed factory answers the same way.
    CHECK_EQ(factory.client("other-key").GetTreatment("other"), "off");
    factory.Destroy();

    split::server_side::Config server_config;
    server_config.set_fallback_treatment("off");
    auto server_factory = split::server_side::SplitFactory::Create("", server_config);
    CHECK(server_factory.IsDestroyed());
    CHECK_EQ(server_factory.client().GetTreatment("user-1", "vip"), "off");
    CHECK((server_factory.client().GetTreatments("user-1", {"a"}) == split::Treatments{{"a", "off"}}));
    server_factory.Destroy();
}

SPLIT_TEST(client_side_clients_are_bound_to_their_key) {
    Backend backend;
    backend.MakeVip("alice");
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    CHECK(split_test::Ready(factory, 10s));

    auto alice = factory.client();
    CHECK(alice.key().matching_key == "alice");
    CHECK_EQ(alice.GetTreatment("vip"), "on");
    CHECK(alice.IsReady());

    auto bob = factory.client("bob");
    CHECK(split_test::Ready(bob, 10s));
    CHECK(bob.IsReady());
    CHECK_EQ(bob.GetTreatment("vip"), "off");
    CHECK_EQ(alice.GetTreatment("vip"), "on");
    CHECK(alice.Track("user", "checkout"));
    CHECK(bob.Track("user", "checkout"));
    CHECK(factory.client("bob").key().matching_key == "bob");
    CHECK_EQ(factory.client("bob").GetTreatment("vip"), "off");
    factory.Destroy();
}

// As in the JavaScript and Dart client-side SDKs, a factory serves any number of keys: the ones past 100
// (the old cap) get real clients that load their own memberships, not the client that does nothing.
SPLIT_TEST(client_side_factory_serves_more_than_one_hundred_keys) {
    constexpr int kKeys = 120;
    Backend backend;
    backend.MakeVip("user-110");
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "user-0", backend.Config(logs));
    CHECK(split_test::Ready(factory, 10s));

    std::vector<split::client_side::SplitClient> clients;
    for (int i = 1; i < kKeys; ++i) clients.push_back(factory.client("user-" + std::to_string(i)));
    for (const auto& client : clients) CHECK(split_test::Ready(client, 10s));
    CHECK_EQ(factory.client("user-110").GetTreatment("vip"), "on");
    CHECK_EQ(factory.client("user-119").GetTreatment("vip"), "off");
    CHECK_EQ(factory.client("user-1").GetTreatment("vip"), "off");
    {
        std::lock_guard<std::mutex> lock(logs->mutex);
        for (const auto& line : logs->lines) CHECK(line.find("could not be added") == std::string::npos);
    }
    factory.Destroy();
}

SPLIT_TEST(a_key_is_not_ready_until_its_own_memberships_arrive) {
    Backend backend;
    backend.MakeVip("alice");
    backend.MakeVip("slow");
    backend.Delay("slow", 600);
    auto logs = std::make_shared<Logs>();
    split::client_side::Config config = backend.Config(logs);
    auto not_ready_level = std::make_shared<std::atomic<int>>(-1);
    config.set_log_level(split::LogLevel::kDebug);  // every line, as before levels existed
    config.set_logger([logs, not_ready_level](split::LogLevel level, const std::string& message) {
        if (message.find("Client is not ready") != std::string::npos) *not_ready_level = static_cast<int>(level);
        std::lock_guard<std::mutex> lock(logs->mutex);
        logs->lines.push_back(message);
    });
    std::mutex mutex;
    std::vector<split::Impression> impressions;
    config.set_impression_listener([&](const split::ImpressionData& data) {
        std::lock_guard<std::mutex> lock(mutex);
        impressions.push_back(data.impression);
    });
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    CHECK(split_test::Ready(factory, 10s));

    auto slow = factory.client("slow");
    CHECK(!slow.IsReady());
    // The first key was not held back.
    CHECK_EQ(factory.client().GetTreatment("vip"), "on");
    const auto before = split::detail::DetailsAccess::Get(slow, "vip");
    CHECK_EQ(before.treatment, "control");
    CHECK(before.error == std::optional<split::EvaluationError>(split::EvaluationError::kNotReady));
    CHECK(before.label == std::optional<std::string>("not ready"));
    // A call made before the client is ready is a warning, not an error.
    CHECK_EQ(not_ready_level->load(), static_cast<int>(split::LogLevel::kWarning));
    CHECK(!split_test::Ready(slow, 50ms));

    CHECK(split_test::Ready(slow, 10s));
    CHECK(slow.IsReady());
    CHECK_EQ(slow.GetTreatment("vip"), "on");

    factory.Destroy();
    std::lock_guard<std::mutex> lock(mutex);
    bool saw_not_ready = false;
    bool saw_on = false;
    for (const auto& i : impressions) {
        if (i.key_name == "slow" && i.label && *i.label == "not ready") saw_not_ready = true;
        if (i.key_name == "slow" && i.treatment == "on") saw_on = true;
    }
    CHECK(saw_not_ready);
    CHECK(saw_on);
}

SPLIT_TEST(events_are_per_key) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    auto alice = factory.client();
    auto bob = factory.client("bob");

    std::atomic<int> alice_ready{0}, bob_ready{0}, alice_updates{0}, bob_updates{0};
    alice.On(split::SdkEvent::kSdkReady, [&](split::SdkEvent, const split::EventMetadata*) { ++alice_ready; });
    bob.On(split::SdkEvent::kSdkReady, [&](split::SdkEvent, const split::EventMetadata*) { ++bob_ready; });
    alice.On(split::SdkEvent::kSdkUpdate, [&](split::SdkEvent, const split::EventMetadata*) { ++alice_updates; });
    bob.On(split::SdkEvent::kSdkUpdate, [&](split::SdkEvent, const split::EventMetadata*) { ++bob_updates; });
    CHECK(WaitUntil([&] { return alice_ready == 1 && bob_ready == 1; }));
    CHECK(split_test::Ready(bob, 10s));

    // A handler registered after readiness is called at once.
    std::atomic<int> late{0};
    bob.On(split::SdkEvent::kSdkReadyFromCache, [&](split::SdkEvent, const split::EventMetadata*) { ++late; });
    CHECK(WaitUntil([&] { return late == 1; }));

    // Bob joins the segment: only bob hears about it.
    std::this_thread::sleep_for(200ms);
    const int alice_before = alice_updates;
    backend.MakeVip("bob");
    CHECK(WaitUntil([&] { return bob_updates >= 1; }));
    CHECK_EQ(alice_updates.load(), alice_before);
    CHECK(WaitUntil([&] { return bob.GetTreatment("vip") == "on"; }));
    CHECK_EQ(alice.GetTreatment("vip"), "off");
    CHECK_EQ(alice_ready.load(), 1);
    CHECK_EQ(bob_ready.load(), 1);
    factory.Destroy();
}

SPLIT_TEST(a_key_that_never_loads_times_out_alone) {
    Backend backend;
    backend.Missing("ghost");
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    CHECK(split_test::Ready(factory, 10s));
    auto ghost = factory.client("ghost");
    std::atomic<int> timed_out{0}, alice_timed_out{0};
    ghost.On(split::SdkEvent::kSdkReadyTimedOut, [&](split::SdkEvent, const split::EventMetadata*) { ++timed_out; });
    factory.client().On(split::SdkEvent::kSdkReadyTimedOut,
                        [&](split::SdkEvent, const split::EventMetadata*) { ++alice_timed_out; });
    CHECK(!split_test::Ready(ghost, 200ms));
    CHECK(WaitUntil([&] { return timed_out == 1; }));
    CHECK(!ghost.IsReady());
    CHECK_EQ(ghost.GetTreatment("vip"), "control");
    CHECK(factory.IsReady());
    CHECK_EQ(alice_timed_out.load(), 0);

    ghost.Destroy();
    std::this_thread::sleep_for(100ms);
    CHECK_EQ(timed_out.load(), 1);
    std::atomic<int> late_timeout{0};
    ghost.On(split::SdkEvent::kSdkReadyTimedOut, [&](split::SdkEvent, const split::EventMetadata*) { ++late_timeout; });
    CHECK(WaitUntil([&] { return late_timeout == 1; }));
    CHECK_EQ(timed_out.load(), 1);
    factory.Destroy();
}

SPLIT_TEST(destroying_any_client_is_permanent_and_leaves_the_factory_running) {
    Backend backend;
    backend.MakeVip("alice");
    backend.MakeVip("bob");
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    auto bob = factory.client("bob");
    CHECK(split_test::Ready(bob, 10s));
    CHECK_EQ(bob.GetTreatment("vip"), "on");

    bob.Destroy();
    CHECK_EQ(bob.GetTreatment("vip"), "control");
    CHECK(!bob.Track("user", "checkout"));
    CHECK(!bob.IsReady());
    CHECK(!split_test::Ready(bob, 10ms));
    CHECK_EQ(factory.client().GetTreatment("vip"), "on");

    // The default client has the same destruction semantics as every other client.
    auto alice = factory.client();
    std::atomic<int> alice_timeouts{0};
    alice.On(split::SdkEvent::kSdkReadyTimedOut,
             [&](split::SdkEvent, const split::EventMetadata*) { ++alice_timeouts; });
    alice.Destroy();
    CHECK_EQ(alice.GetTreatment("vip"), "control");
    CHECK(!alice.Track("user", "checkout"));
    CHECK(!alice.IsReady());
    CHECK(!factory.IsDestroyed());
    CHECK(factory.IsReady());
    CHECK(WaitUntil([&] { return alice_timeouts == 1; }));
    std::atomic<int> late_timeouts{0};
    alice.On(split::SdkEvent::kSdkReadyTimedOut,
             [&](split::SdkEvent, const split::EventMetadata*) { ++late_timeouts; });
    CHECK(WaitUntil([&] { return late_timeouts == 1; }));

    // Another full identity re-registers the retired bootstrap membership; the old client stays destroyed.
    auto alice_other = factory.client(split::Key("alice", "other"));
    CHECK(split_test::Ready(alice_other, 10s));
    CHECK_EQ(alice_other.GetTreatment("vip"), "on");
    CHECK_EQ(alice.GetTreatment("vip"), "control");

    // A destroyed full identity stays destroyed when requested again.
    auto again = factory.client("bob");
    CHECK(!split_test::Ready(again, 10ms));
    CHECK_EQ(again.GetTreatment("vip"), "control");
    CHECK(!again.IsReady());
    factory.Destroy();
    CHECK_EQ(again.GetTreatment("vip"), "control");
}

// The by-reference overloads exist on the key-bound client too, so a temporary can be passed inline.
SPLIT_TEST(a_client_takes_attributes_options_and_properties_by_reference) {
    const auto factory = split::client_side::SplitFactory::Create("", "k");  // does nothing, but must compile and run
    const auto client = factory.client();
    split::EvaluationOptions options;
    CHECK_EQ(client.GetTreatment("f", {{"plan", "pro"}}), "control");
    CHECK_EQ(client.GetTreatment("f", split::Attributes{{"n", std::int64_t(1)}}, options), "control");
    CHECK_EQ(client.GetTreatments({"f", "g"}, {{"plan", "pro"}}).size(), 2u);
    CHECK_EQ(client.GetTreatmentsByFlagSet("s", {{"plan", "pro"}}).size(), 0u);
    CHECK(!client.Track("user", "checkout", 1.0, split::Properties{{"a", std::string("b")}}));
}

SPLIT_TEST(client_identity_uses_the_trimmed_key) {
    Backend backend;
    backend.MakeVip("alice");
    backend.MakeVip("bob");
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", " alice ", backend.Config(logs));
    auto alice = factory.client();
    CHECK(split_test::Ready(alice, 10s));
    CHECK_EQ(alice.key().matching_key, std::string("alice"));
    CHECK_EQ(alice.GetTreatment("vip"), "on");
    CHECK_EQ(alice.GetTreatment("\xEF\xBB\xBFvip\xC2\xA0"), "on");

    auto bob = factory.client(" bob ");
    CHECK(split_test::Ready(bob, 10s));
    CHECK_EQ(bob.key().matching_key, std::string("bob"));
    CHECK_EQ(bob.GetTreatment("vip"), "on");
    factory.Destroy();
}

SPLIT_TEST(client_side_track_uses_dart_property_size_accounting) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    CHECK(split_test::Ready(factory, 10s));
    auto client = factory.client();

    const split::Properties at_limit{{"p", std::string(15871, 'x')}};
    const split::Properties over_limit{{"p", std::string(15872, 'x')}};
    CHECK(client.Track("user", "checkout", std::nullopt, at_limit));
    CHECK(!client.Track("user", "checkout", std::nullopt, over_limit));
    factory.Destroy();
}

SPLIT_TEST(destroy_is_scoped_to_the_full_matching_and_bucketing_identity) {
    Backend backend;
    backend.MakeVip("bob");
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    auto first = factory.client(split::Key("bob", "first"));
    auto second = factory.client(split::Key("bob", "second"));
    CHECK(split_test::Ready(first, 10s));
    CHECK(split_test::Ready(second, 10s));

    first.Destroy();
    CHECK_EQ(first.GetTreatment("vip"), "control");
    CHECK_EQ(second.GetTreatment("vip"), "on");
    CHECK(second.IsReady());
    CHECK_EQ(factory.client(split::Key("bob", "first")).GetTreatment("vip"), "control");
    factory.Destroy();
}

SPLIT_TEST(an_invalid_key_gets_a_client_that_does_nothing) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    CHECK(split_test::Ready(factory, 10s));
    auto invalid = factory.client("");
    CHECK(logs->Contains("client: the key is invalid"));
    CHECK_EQ(invalid.GetTreatment("vip"), "control");
    CHECK(!invalid.Track("user", "checkout"));
    CHECK(!split_test::Ready(invalid, 10ms));
    CHECK(!invalid.IsReady());
    // The factory is unaffected.
    CHECK_EQ(factory.client().GetTreatment("vip"), "off");
    factory.Destroy();
    CHECK(!split_test::Ready(factory.client("late"), 10ms));
}

SPLIT_TEST(a_destroyed_factory_never_makes_a_pending_key_ready) {
    Backend backend;
    backend.Delay("slow", 3000);
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    CHECK(split_test::Ready(factory, 10s));
    auto slow = factory.client("slow");
    CHECK(!slow.IsReady());
    const auto start = std::chrono::steady_clock::now();
    factory.Destroy();
    CHECK(std::chrono::steady_clock::now() - start < 10s);
    CHECK(!slow.IsReady());
    CHECK(!split_test::Ready(slow, 50ms));
}

// Through the public client: a number that is not finite reaches the evaluator as a value the rule cannot read, so
// the rule fails and its negation matches, as in the Dart SDK. The browser attribute validation used to turn it
// into null on its way (JSON has no NaN), which made it a missing attribute and the negated rule false.
SPLIT_TEST(client_side_negated_numeric_rule_matches_a_non_finite_attribute) {
    Backend backend;
    backend.AddFlag(MinorFlag());
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    auto client = factory.client();
    CHECK(split_test::Ready(client, 10s));
    for (const double bad :
         {std::nan(""), std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()}) {
        CHECK_EQ(client.GetTreatment("minor", split::Attributes{{"age", bad}}), "on");
        CHECK_EQ(client.GetTreatments({"minor"}, split::Attributes{{"age", bad}}).at("minor"), "on");
    }
    CHECK_EQ(client.GetTreatment("minor", split::Attributes{{"age", 21.5}}), "off");
    CHECK_EQ(client.GetTreatment("minor", split::Attributes{{"age", 17.5}}), "on");
    // A missing attribute still makes the negated rule false.
    CHECK_EQ(client.GetTreatment("minor", split::Attributes{{"other", 1.0}}), "off");
    CHECK_EQ(client.GetTreatment("minor"), "off");
    // An empty attribute name is still dropped with a warning, and the rest is kept.
    CHECK_EQ(client.GetTreatment("minor", split::Attributes{{"", 1.0}, {"age", std::nan("")}}), "on");
    CHECK(logs->Contains("attribute name must be a non-empty string"));
    factory.Destroy();
}
