// The SDK layer's Dart-parity behavior: the ready timeout, the shared NoOp client, key validation, flag-set
// calls before readiness and the semantics of Destroy.

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "check.hpp"
#include "client_side/product_config.hpp"
#include "core/json.hpp"
#include "mock_server.hpp"
#include "runtime/test_hooks.hpp"
#include "runtime/thread_start.hpp"
#include "sdk/inner.hpp"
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

// "vip" (set s1): on for the keys in the segment `vip`, off for the others.
Json VipFlag() {
    const Json matcher{{"keySelector", {{"trafficType", "user"}}},
                       {"matcherType", "IN_SEGMENT"},
                       {"negate", false},
                       {"userDefinedSegmentMatcherData", {{"segmentName", "vip"}}}};
    return Json{
        {"trafficTypeName", "user"},
        {"name", "vip"},
        {"trafficAllocation", 100},
        {"trafficAllocationSeed", 1},
        {"seed", 1},
        {"status", "ACTIVE"},
        {"killed", false},
        {"defaultTreatment", "off"},
        {"changeNumber", 10},
        {"algo", 2},
        {"sets", Json::array({"s1"})},
        {"conditions", Json::array({Json{{"conditionType", "ROLLOUT"},
                                         {"matcherGroup", {{"combiner", "AND"}, {"matchers", Json::array({matcher})}}},
                                         {"partitions", Json::array({Json{{"treatment", "on"}, {"size", 100}}})},
                                         {"label", "vip"}}})}};
}

struct Logs {
    std::mutex mutex;
    std::vector<std::string> lines;
    int Count(const std::string& text) {
        std::lock_guard<std::mutex> lock(mutex);
        int n = 0;
        for (const auto& l : lines) n += l.find(text) != std::string::npos ? 1 : 0;
        return n;
    }
    bool Contains(const std::string& text) { return Count(text) > 0; }
};

// Counts what the listener saw, by key.
struct Impressions {
    std::mutex mutex;
    std::vector<split::Impression> seen;
    std::vector<split::Impression> For(const std::string& key) {
        std::lock_guard<std::mutex> lock(mutex);
        std::vector<split::Impression> out;
        for (const auto& i : seen) {
            if (i.key_name == key) out.push_back(i);
        }
        return out;
    }
};

// Flags, memberships and the senders, each with a settable delay.
class Backend {
public:
    Backend()
        : server_([this](const split_test::Request& r) -> split_test::Response {
              if (EndsWith(r.path, "/splitChanges")) {
                  const bool first = r.Param("since") == "-1";
                  const Json flags = first ? Json::array({VipFlag()}) : Json::array();
                  return {200,
                          Json{{"ff", {{"d", flags}, {"s", first ? -1 : 10}, {"t", 10}}},
                               {"rbs", {{"d", Json::array()}, {"s", -1}, {"t", -1}}}}
                              .dump(),
                          flags_delay_ms_.load()};
              }
              if (EndsWith(r.path, "/events/bulk")) return {200, "", events_delay_ms_.load()};
              const std::string prefix = "/api/memberships/";
              if (r.raw_path.rfind(prefix, 0) != 0) return {200, ""};
              const std::string key = r.raw_path.substr(prefix.size());
              std::lock_guard<std::mutex> lock(mutex_);
              const auto delay = delays_.find(key);
              const int wait = delay == delays_.end() ? 0 : delay->second;
              if (!failing_prefix_.empty() && key.rfind(failing_prefix_, 0) == 0) return {500, "", wait};
              return {200, R"({"ms":{"k":[]},"ls":{"k":[]}})", wait};
          }) {}

    // Memberships of the keys that start with `prefix` answer 500; an empty prefix fails none.
    void FailMemberships(const std::string& prefix) {
        std::lock_guard<std::mutex> lock(mutex_);
        failing_prefix_ = prefix;
    }
    void DelayFlags(int ms) { flags_delay_ms_ = ms; }
    void DelayEvents(int ms) { events_delay_ms_ = ms; }
    void DelayMemberships(const std::string& key, int ms) {
        std::lock_guard<std::mutex> lock(mutex_);
        delays_[key] = ms;
    }

    // The configuration of either product; a client-side one unless `Config` says otherwise.
    template <typename ProductConfig = split::client_side::Config>
    ProductConfig Config(const std::shared_ptr<Logs>& logs, const std::shared_ptr<Impressions>& impressions = nullptr) {
        ProductConfig config;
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
        if (impressions) {
            config.set_impression_listener([impressions](const split::ImpressionData& data) {
                std::lock_guard<std::mutex> lock(impressions->mutex);
                impressions->seen.push_back(data.impression);
            });
        }
        return config;
    }

    split_test::MockServer& server() { return server_; }

private:
    std::atomic<int> flags_delay_ms_{0};
    std::atomic<int> events_delay_ms_{0};
    std::mutex mutex_;
    std::map<std::string, int> delays_;
    std::string failing_prefix_;
    // Declared last: members are destroyed in reverse order, so the server stops its handler threads
    // before the state the handler reads is destroyed.
    split_test::MockServer server_;
};

// Counts the SDK events of a scope, in the order they fired.
struct Events {
    std::mutex mutex;
    std::vector<split::SdkEvent> order;
    int Count(split::SdkEvent e) {
        std::lock_guard<std::mutex> lock(mutex);
        int n = 0;
        for (const auto& o : order) n += o == e ? 1 : 0;
        return n;
    }
    int IndexOf(split::SdkEvent e) {
        std::lock_guard<std::mutex> lock(mutex);
        for (std::size_t i = 0; i < order.size(); ++i) {
            if (order[i] == e) return static_cast<int>(i);
        }
        return -1;
    }
};

template <typename Client>
void Watch(Client& client, const std::shared_ptr<Events>& events) {
    for (const auto e : {split::SdkEvent::kSdkReady, split::SdkEvent::kSdkReadyTimedOut}) {
        client.On(e, [events](split::SdkEvent fired, const split::EventMetadata*) {
            std::lock_guard<std::mutex> lock(events->mutex);
            events->order.push_back(fired);
        });
    }
}

}  // namespace

// ---- readyTimeout ----

SPLIT_TEST(sdk_layer_ready_timeout_fires_without_a_waiter_and_initialization_goes_on) {
    Backend backend;
    backend.DelayFlags(1500);
    auto logs = std::make_shared<Logs>();
    split::client_side::Config config = backend.Config(logs);
    config.set_ready_timeout(300ms);
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    auto alice = factory.client();
    auto events = std::make_shared<Events>();
    Watch(alice, events);

    // Nobody calls BlockUntilReady: the timer alone fires it.
    CHECK(WaitUntil([&] { return events->Count(split::SdkEvent::kSdkReadyTimedOut) == 1; }, 1200ms));
    CHECK(!alice.IsReady());
    CHECK_EQ(events->Count(split::SdkEvent::kSdkReady), 0);

    // The timeout did not stop the initialization.
    CHECK(WaitUntil([&] { return events->Count(split::SdkEvent::kSdkReady) == 1; }));
    CHECK(alice.IsReady());
    CHECK(events->IndexOf(split::SdkEvent::kSdkReadyTimedOut) < events->IndexOf(split::SdkEvent::kSdkReady));
    CHECK_EQ(events->Count(split::SdkEvent::kSdkReadyTimedOut), 1);
    factory.Destroy();
}

// A huge timeout means "never": the deadline arithmetic must not wrap into the past and time out at once.
SPLIT_TEST(sdk_layer_a_huge_ready_timeout_never_fires) {
    Backend backend;
    backend.DelayFlags(1500);
    auto logs = std::make_shared<Logs>();
    split::client_side::Config config = backend.Config(logs);
    config.set_ready_timeout(std::chrono::milliseconds::max());
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    auto alice = factory.client();
    auto events = std::make_shared<Events>();
    Watch(alice, events);
    std::this_thread::sleep_for(1s);
    CHECK_EQ(events->Count(split::SdkEvent::kSdkReadyTimedOut), 0);
    CHECK(WaitUntil([&] { return events->Count(split::SdkEvent::kSdkReady) == 1; }));
    CHECK_EQ(events->Count(split::SdkEvent::kSdkReadyTimedOut), 0);
    factory.Destroy();
}

SPLIT_TEST(sdk_layer_a_huge_flush_timeout_still_flushes_on_destroy) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    split::client_side::Config config = backend.Config(logs);
    config.set_events_push_rate(std::chrono::hours(1));
    config.set_flush_timeout(std::chrono::milliseconds::max());
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    CHECK(split_test::Ready(factory, 10s));
    CHECK(factory.client().Track("user", "checkout", 1.0));
    factory.Destroy();
    CHECK_EQ(backend.server().Requests("/events/bulk").size(), 1u);
}

SPLIT_TEST(sdk_layer_a_huge_impressions_refresh_rate_does_not_spin) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    split::client_side::Config config = backend.Config(logs);
    config.set_impressions_refresh_rate(std::chrono::milliseconds::max());
    config.set_events_push_rate(std::chrono::milliseconds::max());
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    CHECK(split_test::Ready(factory, 10s));
    CHECK_EQ(factory.client().GetTreatment("vip"), "off");
    CHECK(factory.client().Track("user", "checkout", 1.0));
    std::this_thread::sleep_for(700ms);
    // Nothing is due before the factory is destroyed.
    CHECK(backend.server().Requests("/testImpressions/bulk").empty());
    CHECK(backend.server().Requests("/events/bulk").empty());
    factory.Destroy();
}

SPLIT_TEST(sdk_layer_ready_timeout_does_not_fire_after_ready) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    split::client_side::Config config = backend.Config(logs);
    config.set_ready_timeout(300ms);
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    auto alice = factory.client();
    auto events = std::make_shared<Events>();
    Watch(alice, events);
    CHECK(split_test::Ready(alice, 10s));
    std::this_thread::sleep_for(700ms);
    CHECK_EQ(events->Count(split::SdkEvent::kSdkReady), 1);
    CHECK_EQ(events->Count(split::SdkEvent::kSdkReadyTimedOut), 0);
    factory.Destroy();
}

SPLIT_TEST(sdk_layer_ready_timeout_is_per_key_on_a_client_side_factory) {
    Backend backend;
    backend.DelayMemberships("slow", 4000);
    backend.DelayMemberships("slower", 4000);
    auto logs = std::make_shared<Logs>();
    split::client_side::Config config = backend.Config(logs);
    config.set_ready_timeout(1000ms);
    const auto created = std::chrono::steady_clock::now();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    auto alice = factory.client();
    auto alice_events = std::make_shared<Events>();
    Watch(alice, alice_events);
    CHECK(split_test::Ready(alice, 10s));

    // Added before the factory's deadline: it gets the time that is left.
    std::this_thread::sleep_for(600ms);
    auto slow = factory.client("slow");
    auto slow_events = std::make_shared<Events>();
    Watch(slow, slow_events);
    CHECK(WaitUntil([&] { return slow_events->Count(split::SdkEvent::kSdkReadyTimedOut) == 1; }, 3s));
    CHECK(std::chrono::steady_clock::now() - created < 1900ms);

    // Added after it: a full window of its own.
    auto slower = factory.client("slower");
    const auto added = std::chrono::steady_clock::now();
    auto slower_events = std::make_shared<Events>();
    Watch(slower, slower_events);
    std::this_thread::sleep_for(500ms);
    CHECK_EQ(slower_events->Count(split::SdkEvent::kSdkReadyTimedOut), 0);
    CHECK(WaitUntil([&] { return slower_events->Count(split::SdkEvent::kSdkReadyTimedOut) == 1; }, 3s));
    CHECK(std::chrono::steady_clock::now() - added >= 900ms);

    // The ready key never timed out.
    CHECK_EQ(alice_events->Count(split::SdkEvent::kSdkReadyTimedOut), 0);
    CHECK_EQ(alice_events->Count(split::SdkEvent::kSdkReady), 1);
    factory.Destroy();
}

SPLIT_TEST(sdk_layer_ready_timeout_on_a_server_side_factory) {
    Backend backend;
    backend.DelayFlags(1500);
    auto logs = std::make_shared<Logs>();
    auto config = backend.Config<split::server_side::Config>(logs);
    config.set_ready_timeout(300ms);
    auto factory = split::server_side::SplitFactory::Create("server-sdk-key", config);
    auto client = factory.client();
    auto events = std::make_shared<Events>();
    Watch(client, events);
    CHECK(WaitUntil([&] { return events->Count(split::SdkEvent::kSdkReadyTimedOut) == 1; }, 1200ms));
    CHECK(!factory.IsReady());
    CHECK(WaitUntil([&] { return events->Count(split::SdkEvent::kSdkReady) == 1; }));
    CHECK_EQ(events->Count(split::SdkEvent::kSdkReadyTimedOut), 1);
    factory.Destroy();
}

SPLIT_TEST(sdk_layer_a_non_positive_ready_timeout_never_fires) {
    Backend backend;
    backend.DelayFlags(900);
    auto logs = std::make_shared<Logs>();
    split::client_side::Config config = backend.Config(logs);
    config.set_ready_timeout(0ms);
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    auto alice = factory.client();
    auto events = std::make_shared<Events>();
    Watch(alice, events);
    CHECK(WaitUntil([&] { return events->Count(split::SdkEvent::kSdkReady) == 1; }));
    CHECK_EQ(events->Count(split::SdkEvent::kSdkReadyTimedOut), 0);
    factory.Destroy();
}

SPLIT_TEST(sdk_layer_the_default_ready_timeout_is_ten_seconds) {
    // Documented default (HDH, Thin spec and Dart all say 10 s); asserted on the value, not by waiting for it.
    const split::client_side::Config config;
    CHECK(split::client_side::SettingsOf(config).ready_timeout == 10s);
    // A factory built from the default configuration starts and stops with that timer armed and cancels it
    // at once on Destroy.
    Backend backend;
    auto logs = std::make_shared<Logs>();
    split::client_side::Config from_backend = backend.Config(logs);
    from_backend.set_ready_timeout(split::CommonSettings{}.ready_timeout);
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", from_backend);
    auto alice = factory.client();
    CHECK(split_test::Ready(alice, 10s));
    factory.Destroy();
    CHECK(!logs->Contains("Ready timeout reached"));
}

SPLIT_TEST(sdk_layer_destroy_cancels_the_ready_timer_at_once) {
    Backend backend;
    backend.DelayFlags(3000);
    auto logs = std::make_shared<Logs>();
    split::client_side::Config config = backend.Config(logs);
    config.set_ready_timeout(std::chrono::hours(1));
    config.set_flush_timeout(200ms);
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    auto other = factory.client("bob");
    std::this_thread::sleep_for(100ms);
    const auto start = std::chrono::steady_clock::now();
    factory.Destroy();
    CHECK(std::chrono::steady_clock::now() - start < 2500ms);
}

// ---- the shared NoOp client ----

// The client of a refused key answers like the factory would for an unready key: with the configured fallback
// treatments, not with control.
SPLIT_TEST(sdk_layer_the_shared_noop_client_answers_with_the_configured_fallback_treatments) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    split::client_side::Config config = backend.Config(logs);
    config.set_fallback_treatment("fb");
    config.set_flag_fallback_treatment("vip", "fb-vip", std::string("{\"a\":1}"));
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    CHECK(split_test::Ready(factory, 10s));
    auto invalid = factory.client("");
    CHECK_EQ(invalid.GetTreatment("anything"), "fb");
    const auto vip = invalid.GetTreatmentWithConfig("vip");
    CHECK(vip.treatment == "fb-vip" && vip.config == std::optional<std::string>("{\"a\":1}"));
    CHECK((invalid.GetTreatments({"vip", "other"}) == split::Treatments{{"vip", "fb-vip"}, {"other", "fb"}}));
    CHECK(!invalid.IsReady());
    factory.Destroy();
}

SPLIT_TEST(sdk_layer_invalid_keys_share_one_noop_client_and_each_logs_an_error) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    const auto inner_config = backend.Config(logs);
    auto inner = split::detail::Inner::Create(
        split::detail::ClientSideEdition(), "client-sdk-key", split::client_side::SettingsOf(inner_config),
        split::detail::ClientProductConfig(split::client_side::SettingsOf(inner_config)), std::string("alice"));
    CHECK(inner->SharedNoOp().get() == inner->SharedNoOp().get());
    CHECK(inner->SharedNoOp().get() != inner.get());
    CHECK(inner->SharedNoOp()->IsNoOp());
    inner->Destroy();

    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    CHECK(split_test::Ready(factory, 10s));
    for (const char* key : {"", "  "}) {
        auto invalid = factory.client(key);
        CHECK_EQ(invalid.GetTreatment("vip"), "control");
        CHECK(!invalid.IsReady());
    }
    auto long_key = factory.client(std::string(251, 'k'));
    CHECK_EQ(long_key.GetTreatment("vip"), "control");
    CHECK_EQ(logs->Count("client: the key is invalid"), 3);
    factory.Destroy();
}

SPLIT_TEST(sdk_layer_noop_clients_fire_the_configured_ready_timeout) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    auto config = backend.Config(logs);
    config.set_ready_timeout(50ms);
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    CHECK(split_test::Ready(factory, 10s));
    // On a slow host (QEMU on the RDK pipeline) the real factory can miss its own 50 ms deadline and rightly log
    // the warning before it becomes ready; only the NoOp clients created below must not add to it.
    const int warnings_before = logs->Count("keeps trying in the background");

    auto invalid = factory.client("");
    auto events = std::make_shared<Events>();
    Watch(invalid, events);
    CHECK(WaitUntil([&] { return events->Count(split::SdkEvent::kSdkReadyTimedOut) == 1; }, 1s));
    CHECK_EQ(events->Count(split::SdkEvent::kSdkReady), 0);
    CHECK(!invalid.IsReady());

    auto another = factory.client(" ");
    auto late_events = std::make_shared<Events>();
    Watch(another, late_events);
    CHECK(WaitUntil([&] { return late_events->Count(split::SdkEvent::kSdkReadyTimedOut) == 1; }, 1s));
    CHECK_EQ(logs->Count("keeps trying in the background"), warnings_before);
    factory.Destroy();
}

SPLIT_TEST(sdk_layer_server_side_noop_factory_does_not_emit_a_timeout) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    auto config = backend.Config<split::server_side::Config>(logs);
    config.set_ready_timeout(50ms);
    auto factory = split::server_side::SplitFactory::Create("", config);
    auto client = factory.client();
    auto events = std::make_shared<Events>();
    Watch(client, events);
    std::this_thread::sleep_for(150ms);
    CHECK_EQ(events->Count(split::SdkEvent::kSdkReadyTimedOut), 0);
    CHECK_EQ(events->Count(split::SdkEvent::kSdkReady), 0);
    factory.Destroy();
}

SPLIT_TEST(sdk_layer_noop_factory_destroy_cancels_its_ready_timeout) {
    split::client_side::Config config;
    config.set_ready_timeout(50ms);
    auto factory = split::client_side::SplitFactory::Create("", "alice", config);
    auto client = factory.client();
    auto events = std::make_shared<Events>();
    Watch(client, events);
    factory.Destroy();
    std::this_thread::sleep_for(150ms);
    CHECK_EQ(events->Count(split::SdkEvent::kSdkReadyTimedOut), 0);
    CHECK_EQ(events->Count(split::SdkEvent::kSdkReady), 0);
}

// ---- key validation ----

SPLIT_TEST(sdk_layer_client_validates_the_matching_and_the_bucketing_key) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    CHECK(split_test::Ready(factory, 10s));

    const split::Key empty_bucketing("bob", "");
    const split::Key long_bucketing("bob", std::string(251, 'b'));
    const split::Key long_matching(std::string(251, 'm'));
    for (const split::Key& key : {empty_bucketing, long_bucketing, long_matching}) {
        const int before = logs->Count("client: the key is invalid");
        auto client = factory.client(key);
        CHECK_EQ(logs->Count("client: the key is invalid"), before + 1);
        CHECK(!split_test::Ready(client, 10ms));
        CHECK_EQ(client.GetTreatment("vip"), "control");
    }
    // The limit itself is valid, for both keys.
    auto limit = factory.client(split::Key(std::string(250, 'm'), std::string(250, 'b')));
    CHECK(split_test::Ready(limit, 10s));
    CHECK_EQ(limit.GetTreatment("vip"), "off");
    factory.Destroy();
}

SPLIT_TEST(sdk_layer_factory_creation_rejects_an_invalid_bucketing_or_matching_key) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    const split::client_side::Config config = backend.Config(logs);
    for (const split::Key& key :
         {split::Key("alice", ""), split::Key("alice", std::string(251, 'b')), split::Key(std::string(251, 'a'))}) {
        const auto tried = split::client_side::SplitFactory::TryCreate("client-sdk-key", key, config);
        CHECK(!tried.ok());
        CHECK(tried.error && tried.error->kind() == split::SdkError::Kind::kStart);
        auto created = split::client_side::SplitFactory::Create("client-sdk-key", key, config);
        CHECK(created.IsDestroyed());
    }
    CHECK(split::client_side::SplitFactory::TryCreate("client-sdk-key", split::Key("alice", "b"), config).ok());
}

SPLIT_TEST(sdk_layer_a_key_over_250_characters_evaluates_to_control_and_records_nothing) {
    Backend backend;
    const std::string key(251, 'x');

    // A client-side factory does not serve such a key: it hands back a client that does nothing.
    auto logs = std::make_shared<Logs>();
    auto impressions = std::make_shared<Impressions>();
    auto factory =
        split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs, impressions));
    CHECK(split_test::Ready(factory, 10s));
    CHECK_EQ(factory.client(key).GetTreatment("vip"), "control");
    CHECK_EQ(factory.client(split::Key("alice", key)).GetTreatment("vip"), "control");
    CHECK(logs->Contains("bucketing_key too long"));
    factory.Destroy();
    CHECK(impressions->For(key).empty());
    CHECK(impressions->For("alice").empty());

    // A server-side factory serves every key and validates it.
    auto server_logs = std::make_shared<Logs>();
    auto server_impressions = std::make_shared<Impressions>();
    auto server = split::server_side::SplitFactory::Create(
        "server-sdk-key", backend.Config<split::server_side::Config>(server_logs, server_impressions));
    CHECK(split_test::Ready(server, 10s));
    CHECK_EQ(server.client().GetTreatment(key, "vip"), "control");
    CHECK(server_logs->Contains("key too long"));
    server.Destroy();
    CHECK(server_impressions->For(key).empty());
}

// ---- flag sets before ready ----

SPLIT_TEST(sdk_layer_flag_set_calls_before_ready_return_nothing_and_record_nothing) {
    Backend backend;
    backend.DelayMemberships("slow", 1500);
    auto logs = std::make_shared<Logs>();
    auto impressions = std::make_shared<Impressions>();
    auto factory =
        split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs, impressions));
    CHECK(split_test::Ready(factory, 10s));
    auto slow = factory.client("slow");
    CHECK(!slow.IsReady());

    CHECK(slow.GetTreatmentsByFlagSet("s1").empty());
    CHECK(slow.GetTreatmentsByFlagSets({"s1"}).empty());
    CHECK(slow.GetTreatmentsWithConfigByFlagSet("s1").empty());
    CHECK(slow.GetTreatmentsWithConfigByFlagSets({"s1"}).empty());
    CHECK(impressions->For("slow").empty());

    // A single flag and a list still answer control and record "not ready".
    CHECK_EQ(slow.GetTreatment("vip"), "control");
    CHECK((slow.GetTreatments({"vip"}) == split::Treatments{{"vip", "control"}}));
    std::this_thread::sleep_for(100ms);

    CHECK(split_test::Ready(slow, 10s));
    CHECK((slow.GetTreatmentsByFlagSet("s1") == split::Treatments{{"vip", "off"}}));
    factory.Destroy();
    const auto seen = impressions->For("slow");
    int not_ready = 0, evaluated = 0;
    for (const auto& i : seen) {
        (i.label == std::optional<std::string>("not ready") ? not_ready : evaluated) += 1;
    }
    CHECK_EQ(not_ready, 2);
    CHECK_EQ(evaluated, 1);
}

SPLIT_TEST(sdk_layer_server_side_flag_set_calls_before_ready_record_nothing) {
    Backend backend;
    backend.DelayFlags(1200);
    auto logs = std::make_shared<Logs>();
    auto impressions = std::make_shared<Impressions>();
    auto factory = split::server_side::SplitFactory::Create(
        "server-sdk-key", backend.Config<split::server_side::Config>(logs, impressions));
    auto client = factory.client();
    CHECK(client.GetTreatmentsByFlagSet("user-1", "s1").empty());
    CHECK(client.GetTreatmentsWithConfigByFlagSets("user-1", {"s1"}).empty());
    CHECK_EQ(client.GetTreatment("user-1", "vip"), "control");
    CHECK(split_test::Ready(factory, 10s));
    factory.Destroy();
    const auto seen = impressions->For("user-1");
    CHECK_EQ(seen.size(), 1u);
    CHECK(!seen.empty() && seen[0].label == std::optional<std::string>("not ready"));
}

// ---- Destroy ----

SPLIT_TEST(sdk_layer_destroying_a_non_first_client_flushes_its_pending_data_first) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    split::client_side::Config config = backend.Config(logs);
    config.set_events_push_rate(std::chrono::hours(1));
    config.set_impressions_refresh_rate(std::chrono::hours(1));
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    auto bob = factory.client("bob");
    CHECK(split_test::Ready(bob, 10s));
    CHECK_EQ(bob.GetTreatment("vip"), "off");
    CHECK(bob.Track("user", "checkout", 1.0));
    CHECK(backend.server().Requests("/events/bulk").empty());

    bob.Destroy();
    const auto events = backend.server().Requests("/events/bulk");
    CHECK_EQ(events.size(), 1u);
    CHECK(!events.empty() && events[0].body.find("\"bob\"") != std::string::npos);
    const auto impressions = backend.server().Requests("/testImpressions/bulk");
    CHECK_EQ(impressions.size(), 1u);
    CHECK(!impressions.empty() && impressions[0].body.find("\"bob\"") != std::string::npos);

    CHECK(factory.client().Track("user", "default-client", 1.0));
    factory.client().Destroy();
    const auto after_default = backend.server().Requests("/events/bulk");
    CHECK_EQ(after_default.size(), 2u);
    CHECK(after_default.back().body.find("\"alice\"") != std::string::npos);
    factory.Destroy();
}

SPLIT_TEST(sdk_layer_a_destroyed_key_asked_for_again_stays_destroyed) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    auto bob = factory.client("bob");
    CHECK(split_test::Ready(bob, 10s));
    bob.Destroy();
    CHECK_EQ(bob.GetTreatment("vip"), "control");
    CHECK(!bob.IsReady());

    auto again = factory.client("bob");
    CHECK(!split_test::Ready(again, 10ms));
    CHECK_EQ(again.GetTreatment("vip"), "control");
    CHECK(!again.IsReady());
    CHECK_EQ(bob.GetTreatment("vip"), "control");
    factory.Destroy();
}

SPLIT_TEST(sdk_layer_a_second_concurrent_destroy_waits_for_the_first_flush) {
    Backend backend;
    backend.DelayEvents(900);
    auto logs = std::make_shared<Logs>();
    split::client_side::Config config = backend.Config(logs);
    config.set_events_push_rate(std::chrono::hours(1));
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    CHECK(split_test::Ready(factory, 10s));
    CHECK(factory.client().Track("user", "checkout", 1.0));

    std::chrono::steady_clock::time_point first_end, second_end;
    std::thread first([&] {
        factory.Destroy();
        first_end = std::chrono::steady_clock::now();
    });
    CHECK(WaitUntil([&] { return factory.IsDestroyed(); }));
    const auto second_start = std::chrono::steady_clock::now();
    factory.Destroy();
    second_end = std::chrono::steady_clock::now();
    first.join();
    // The second call did not return before the first one had sent the events (the server answers after 0.9 s).
    CHECK(second_end - second_start >= 500ms);
    CHECK(second_end >= first_end - 50ms);
    CHECK_EQ(backend.server().Requests("/events/bulk").size(), 1u);

    // Destroying again afterwards returns at once.
    const auto again = std::chrono::steady_clock::now();
    factory.Destroy();
    CHECK(std::chrono::steady_clock::now() - again < 500ms);
}

// ---- a thread that cannot be started ----

namespace {
// Makes the next N thread starts of the runtime fail, and restores the normal behaviour on exit.
struct FailThreadStarts {
    explicit FailThreadStarts(int count, int skips = 0) {
        split::runtime::ThreadStartSkips() = skips;
        split::runtime::ThreadStartFailures() = count;
    }
    ~FailThreadStarts() {
        split::runtime::ThreadStartFailures() = 0;
        split::runtime::ThreadStartSkips() = 0;
    }
};
}  // namespace

SPLIT_TEST(sdk_layer_noop_creation_never_throws_when_a_thread_cannot_start) {
    split::client_side::Config config;
    config.set_fallback_treatment("fb");
    {
        FailThreadStarts fail(1);
        auto factory = split::client_side::SplitFactory::Create("", "alice", config);
        auto client = factory.client();
        CHECK_EQ(client.GetTreatment("vip"), "fb");
        client.On(split::SdkEvent::kSdkReadyTimedOut, [](split::SdkEvent, const split::EventMetadata*) {});
        factory.Destroy();
    }

    Backend backend;
    auto logs = std::make_shared<Logs>();
    auto live_config = backend.Config(logs);
    live_config.set_fallback_treatment("fb");
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", live_config);
    CHECK(split_test::Ready(factory, 10s));
    {
        FailThreadStarts fail(1);
        auto invalid = factory.client("");
        CHECK_EQ(invalid.GetTreatment("vip"), "fb");
        invalid.On(split::SdkEvent::kSdkReadyTimedOut, [](split::SdkEvent, const split::EventMetadata*) {});
    }
    factory.Destroy();
}

// The NoOp error names the part that could not start and keeps the operating system's reason.
SPLIT_TEST(sdk_layer_noop_creation_failure_log_names_the_failed_part_and_its_reason) {
    for (const int skips : {0, 1}) {
        auto logs = std::make_shared<Logs>();
        split::client_side::Config config;
        config.set_log_level(split::LogLevel::kDebug);  // every line, as before levels existed
        config.set_logger([logs](split::LogLevel, const std::string& message) {
            std::lock_guard<std::mutex> lock(logs->mutex);
            logs->lines.push_back(message);
        });
        {
            // Skipping one start lets the dispatcher run and fails the readiness timer.
            FailThreadStarts fail(1, skips);
            auto factory = split::client_side::SplitFactory::Create("", "alice", config);
            factory.Destroy();
        }
        const std::string part = skips == 0 ? "event dispatcher" : "readiness timeout";
        CHECK_EQ(logs->Count("Could not start the NoOp " + part + " ("), 1);
        CHECK_EQ(logs->Count("Could not start the NoOp"), 1);
        const std::string reason = std::make_error_code(std::errc::resource_unavailable_try_again).message();
        CHECK(logs->Contains(reason));
    }
}

SPLIT_TEST(sdk_layer_noop_factory_destroy_is_safe_from_many_threads) {
    split::client_side::Config config;
    config.set_ready_timeout(50ms);
    auto factory = split::client_side::SplitFactory::Create("", "alice", config);
    auto client = factory.client();
    std::atomic<int> timed_out{0};
    client.On(split::SdkEvent::kSdkReadyTimedOut, [&](split::SdkEvent, const split::EventMetadata*) { ++timed_out; });
    std::atomic<int> errors{0};
    std::vector<std::thread> workers;
    for (int i = 0; i < 8; ++i) {
        workers.emplace_back([&] {
            try {
                factory.Destroy();
            } catch (...) {
                ++errors;
            }
        });
    }
    for (auto& worker : workers) worker.join();
    CHECK_EQ(errors.load(), 0);
    std::this_thread::sleep_for(100ms);
    CHECK_EQ(timed_out.load(), 0);
}

SPLIT_TEST(sdk_layer_flush_on_destroy_works_when_no_thread_can_be_started) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    split::client_side::Config config = backend.Config(logs);
    config.set_events_push_rate(std::chrono::hours(1));
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    CHECK(split_test::Ready(factory, 10s));
    CHECK(factory.client().Track("user", "checkout", 1.0));
    {
        FailThreadStarts fail(1000);
        factory.Destroy();
    }
    CHECK_EQ(backend.server().Requests("/events/bulk").size(), 1u);
}

SPLIT_TEST(sdk_layer_polling_continues_on_one_thread_when_the_segments_thread_cannot_start) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    split::client_side::Config config = backend.Config(logs);
    FailThreadStarts fail(1, 2);  // The dispatcher and ready timer start before segment polling.
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    CHECK(split_test::Ready(factory, 10s));
    CHECK(WaitUntil([&] { return backend.server().Requests("/api/memberships/alice").size() >= 3u; }));
    CHECK(logs->Contains("polling segments on the flags thread"));
    factory.Destroy();
}

SPLIT_TEST(sdk_layer_a_key_whose_loading_thread_cannot_start_is_rolled_back_and_can_be_added_again) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    CHECK(split_test::Ready(factory, 10s));
    // The polling threads are running once alice's memberships are fetched again: they do not take the failure.
    CHECK(WaitUntil([&] { return backend.server().Requests("/api/memberships/alice").size() >= 2u; }));
    {
        FailThreadStarts fail(1);
        auto bob = factory.client("bob");
        CHECK(!bob.IsReady());
        CHECK_EQ(bob.GetTreatment("vip"), "control");
    }
    // One failure, one error line: the client layer does not log it again.
    CHECK_EQ(logs->Count("Could not start the thread that loads the memberships"), 1);
    CHECK(!logs->Contains("the key could not be added"));
    auto bob = factory.client("bob");
    CHECK(WaitUntil([&] { return bob.IsReady(); }));
    factory.Destroy();
}

// A failed thread start while the first key comes back (its default client was destroyed) rolls back all of it:
// the next identity with that matching key loads it again instead of finding it served and never loaded.
SPLIT_TEST(sdk_layer_a_failed_reactivation_of_the_first_key_can_be_retried) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    CHECK(split_test::Ready(factory, 10s));
    CHECK(WaitUntil([&] { return backend.server().Requests("/api/memberships/alice").size() >= 2u; }));
    factory.client().Destroy();
    {
        FailThreadStarts fail(1);
        auto first = factory.client(split::Key("alice", "one"));
        CHECK(!first.IsReady());
    }
    CHECK(logs->Contains("Could not start the thread that loads the memberships"));
    auto second = factory.client(split::Key("alice", "two"));
    CHECK(split_test::Ready(second, 10s));
    CHECK(second.IsReady());
    factory.Destroy();
}

// Destroying the default client before the first synchronization has loaded its memberships retires the first
// key. The synchronization goes on with the flags alone; it must not look for the retired key (which used to
// throw std::out_of_range on the sync thread and end the process).
SPLIT_TEST(sdk_layer_destroying_the_default_client_before_the_first_sync_is_safe) {
    for (const int delay : {0, 400}) {
        Backend backend;
        backend.DelayMemberships("alice", delay);
        auto logs = std::make_shared<Logs>();
        auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
        auto alice = factory.client();
        alice.Destroy();
        CHECK(WaitUntil([&] { return factory.IsReady(); }));
        CHECK(!alice.IsReady());
        auto bob = factory.client("bob");
        CHECK(split_test::Ready(bob, 10s));
        // The first key can come back under another full identity, and loads like any other key.
        auto alice_again = factory.client(split::Key("alice", "again"));
        CHECK(split_test::Ready(alice_again, 10s));
        factory.Destroy();
    }
}

// A second full identity whose matching key is already being loaded (another bucketing key) still gets its own
// ready timer: both identities time out, then both become ready, as every client does in the Dart SDK.
SPLIT_TEST(sdk_layer_every_identity_of_a_pending_key_gets_its_own_ready_timeout) {
    Backend backend;
    backend.DelayMemberships("bob", 1500);
    auto logs = std::make_shared<Logs>();
    split::client_side::Config config = backend.Config(logs);
    config.set_ready_timeout(300ms);
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    CHECK(split_test::Ready(factory, 10s));
    auto one = factory.client(split::Key("bob", "one"));
    auto two = factory.client(split::Key("bob", "two"));
    auto one_events = std::make_shared<Events>();
    auto two_events = std::make_shared<Events>();
    Watch(one, one_events);
    Watch(two, two_events);
    CHECK(WaitUntil([&] {
        return one_events->Count(split::SdkEvent::kSdkReadyTimedOut) == 1 &&
               two_events->Count(split::SdkEvent::kSdkReadyTimedOut) == 1;
    }));
    CHECK(WaitUntil([&] {
        return one_events->Count(split::SdkEvent::kSdkReady) == 1 && two_events->Count(split::SdkEvent::kSdkReady) == 1;
    }));
    CHECK(one.IsReady());
    CHECK(two.IsReady());
    factory.Destroy();
}

// There is no limit on the keys of a client-side factory, so their first loads share a bounded set of threads:
// keys that keep failing do not each hold a thread while they wait to retry, and they all load once the service
// recovers. The threads end when nothing is left to load.
SPLIT_TEST(sdk_layer_many_failing_keys_load_on_a_bounded_number_of_threads) {
    constexpr int kKeys = 250;
    constexpr std::size_t kMaxLoaders = 4;
    Backend backend;
    auto logs = std::make_shared<Logs>();
    split::client_side::Config config = backend.Config(logs);
    // Only the loaders fetch the new keys here, not the periodic membership poll.
    config.set_features_refresh_rate(1h);
    config.set_segments_refresh_rate(1h);
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    CHECK(split_test::Ready(factory, 10s));
    backend.FailMemberships("k-");
    split::runtime::MembershipLoadersPeak() = 0;
    std::vector<split::client_side::SplitClient> clients;
    for (int i = 0; i < kKeys; ++i) clients.push_back(factory.client("k-" + std::to_string(i)));
    CHECK(WaitUntil([&] { return backend.server().Requests("/api/memberships/k-249").size() >= 2u; }, 20s));
    CHECK(split::runtime::MembershipLoadersPeak().load() <= kMaxLoaders);
    CHECK(split::runtime::MembershipLoadersRunning().load() <= kMaxLoaders);
    for (const auto& client : clients) CHECK(!client.IsReady());

    backend.FailMemberships("");
    CHECK(WaitUntil(
        [&] {
            for (const auto& client : clients) {
                if (!client.IsReady()) return false;
            }
            return true;
        },
        30s));
    CHECK(WaitUntil([&] { return split::runtime::MembershipLoadersRunning().load() == 0; }));
    CHECK(split::runtime::MembershipLoadersPeak().load() <= kMaxLoaders);
    factory.Destroy();
}

// ---- concurrent key operations ----

SPLIT_TEST(sdk_layer_a_load_that_ends_after_its_key_was_removed_does_not_mark_a_new_registration_loaded) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    const auto config = backend.Config(logs);
    auto inner = split::detail::Inner::Create(
        split::detail::ClientSideEdition(), "client-sdk-key", split::client_side::SettingsOf(config),
        split::detail::ClientProductConfig(split::client_side::SettingsOf(config)), std::string("alice"));
    CHECK(inner->WaitReady("alice", 10s));

    std::mutex mutex;
    std::condition_variable cv;
    bool entered = false;
    bool release = false;
    bool first = true;
    split::runtime::MembershipsStoredHook::Set([&](const std::string& key) {
        if (key != "bob") return;
        std::unique_lock<std::mutex> lock(mutex);
        if (!first) return;
        first = false;
        entered = true;
        cv.notify_all();
        cv.wait(lock, [&] { return release; });
    });
    // The first load of "bob" has stored its memberships and waits just before it reports them.
    CHECK(inner->AddKey("bob"));
    {
        std::unique_lock<std::mutex> lock(mutex);
        CHECK(cv.wait_for(lock, 10s, [&] { return entered; }));
    }
    CHECK(inner->RemoveKey("bob"));
    // The key comes back, with a slow load of its own that has not finished.
    backend.DelayMemberships("bob", 1500);
    CHECK(inner->AddKey("bob"));
    {
        std::lock_guard<std::mutex> lock(mutex);
        release = true;
    }
    cv.notify_all();
    std::this_thread::sleep_for(300ms);
    // The stale report of the first load must not make the new registration look loaded.
    CHECK(!inner->KeyReady("bob"));
    CHECK(!inner->WaitReady("bob", 0ms));
    CHECK(inner->WaitReady("bob", 10s));
    CHECK(inner->KeyReady("bob"));
    split::runtime::MembershipsStoredHook::Set(nullptr);
    inner->Destroy();
}

// A fetch that has its result and is about to store it when its key is removed must not store it: removing the key
// retires its feed (under the feed's commit lock) and then drops the stored memberships, and that has to be final.
SPLIT_TEST(sdk_layer_a_fetch_that_is_about_to_store_when_its_key_is_removed_stores_nothing) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    const auto config = backend.Config(logs);
    auto inner = split::detail::Inner::Create(
        split::detail::ClientSideEdition(), "client-sdk-key", split::client_side::SettingsOf(config),
        split::detail::ClientProductConfig(split::client_side::SettingsOf(config)), std::string("alice"));
    CHECK(inner->WaitReady("alice", 10s));

    std::mutex mutex;
    std::condition_variable cv;
    bool entered = false;
    bool release = false;
    bool first = true;
    split::runtime::MembershipsBeforeStoreHook::Set([&](const std::string& key) {
        if (key != "bob") return;
        std::unique_lock<std::mutex> lock(mutex);
        if (!first) return;
        first = false;
        entered = true;
        cv.notify_all();
        cv.wait(lock, [&] { return release; });
    });
    // The first fetch of "bob" has its memberships and waits just before it stores them.
    CHECK(inner->AddKey("bob"));
    {
        std::unique_lock<std::mutex> lock(mutex);
        CHECK(cv.wait_for(lock, 10s, [&] { return entered; }));
    }
    CHECK(inner->RemoveKey("bob"));
    {
        std::lock_guard<std::mutex> lock(mutex);
        release = true;
    }
    cv.notify_all();
    std::this_thread::sleep_for(400ms);
    // The late fetch stored nothing: the removed key has no memberships, so it is neither served nor ready.
    CHECK(!inner->ServesKey("bob"));
    CHECK(!inner->KeyReady("bob"));
    split::runtime::MembershipsBeforeStoreHook::Set(nullptr);
    inner->Destroy();
}

// AddKey and RemoveKey are one at a time. A RemoveKey that runs while an AddKey is between registering the key and
// arming its ready timer must wait for it; otherwise the timer is armed for a key that is already gone and later
// reports a ready timeout for it.
SPLIT_TEST(sdk_layer_a_key_removed_while_it_is_being_added_leaves_no_ready_timer_behind) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    auto config = backend.Config(logs);
    config.set_ready_timeout(400ms);
    auto inner = split::detail::Inner::Create(
        split::detail::ClientSideEdition(), "client-sdk-key", split::client_side::SettingsOf(config),
        split::detail::ClientProductConfig(split::client_side::SettingsOf(config)), std::string("alice"));
    CHECK(inner->WaitReady("alice", 10s));
    // The factory's own deadline has passed, so a key added now gets a full window of its own.
    std::this_thread::sleep_for(500ms);
    const int warnings_before = logs->Count("Ready timeout reached");

    std::mutex mutex;
    std::condition_variable cv;
    bool entered = false;
    bool release = false;
    split::runtime::KeyRegisteredHook::Set([&](const std::string& key) {
        if (key != "bob") return;
        std::unique_lock<std::mutex> lock(mutex);
        entered = true;
        cv.notify_all();
        cv.wait(lock, [&] { return release; });
    });
    std::thread adder([&] { CHECK(inner->AddKey("bob")); });
    {
        std::unique_lock<std::mutex> lock(mutex);
        CHECK(cv.wait_for(lock, 10s, [&] { return entered; }));
    }
    std::atomic<bool> removed{false};
    std::thread remover([&] { removed = inner->RemoveKey("bob"); });
    // Without the key operation lock the removal finishes now, while the add is still parked.
    std::this_thread::sleep_for(300ms);
    {
        std::lock_guard<std::mutex> lock(mutex);
        release = true;
    }
    cv.notify_all();
    adder.join();
    remover.join();
    split::runtime::KeyRegisteredHook::Set(nullptr);
    CHECK(removed.load());
    CHECK(!inner->ServesKey("bob"));
    // Longer than the ready timeout: a timer left armed for the removed key would have fired by now.
    std::this_thread::sleep_for(700ms);
    CHECK_EQ(logs->Count("Ready timeout reached"), warnings_before);
    inner->Destroy();
}

SPLIT_TEST(sdk_layer_concurrent_destroy_and_lookup_keep_the_client_destroyed) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    CHECK(split_test::Ready(factory, 10s));
    std::atomic<bool> stop{false};
    std::thread remover([&] {
        while (!stop) factory.client("k").Destroy();
    });
    std::thread adder([&] {
        while (!stop) factory.client("k");
    });
    std::this_thread::sleep_for(1500ms);
    stop = true;
    remover.join();
    adder.join();
    auto client = factory.client("k");
    auto events = std::make_shared<Events>();
    Watch(client, events);
    CHECK(WaitUntil([&] { return events->Count(split::SdkEvent::kSdkReadyTimedOut) >= 1; }));
    CHECK(!client.IsReady());
    CHECK_EQ(client.GetTreatment("vip"), "control");
    factory.Destroy();
}
