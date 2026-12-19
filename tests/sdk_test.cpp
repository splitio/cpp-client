#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "check.hpp"
#include "core/json.hpp"
#include "runtime/http.hpp"
#include "sanitize_helpers.hpp"
#include "sdk/inner.hpp"
#include "sdk/try_create.hpp"
#include "server_config.hpp"
#include "split/client_side.hpp"
#include "split/server_side.hpp"
#include "split/version.hpp"

using namespace std::chrono_literals;
using split::core::Json;

namespace {

Json MakeFlag(const std::string& name, const std::string& treatment, const std::vector<std::string>& sets,
              const std::string& default_treatment = "off") {
    return Json{
        {"trafficTypeName", "user"},
        {"name", name},
        {"trafficAllocation", 100},
        {"trafficAllocationSeed", 1},
        {"seed", 1},
        {"status", "ACTIVE"},
        {"killed", false},
        {"defaultTreatment", default_treatment},
        {"changeNumber", 10},
        {"algo", 2},
        {"configurations", {{"on", "{\"color\":\"blue\"}"}}},
        {"sets", sets},
        {"impressionsDisabled", false},
        {"prerequisites", Json::array()},
        {"conditions", Json::array({Json{{"conditionType", "ROLLOUT"},
                                         {"matcherGroup",
                                          {{"combiner", "AND"},
                                           {"matchers", Json::array({Json{{"keySelector", {{"trafficType", "user"}}},
                                                                          {"matcherType", "ALL_KEYS"},
                                                                          {"negate", false}}})}}},
                                         {"partitions", Json::array({Json{{"treatment", treatment}, {"size", 100}},
                                                                     Json{{"treatment", "off"}, {"size", 0}}})},
                                         {"label", "default rule"}}})}};
}

std::filesystem::path MakeTempDir() {
    static std::atomic<int> n{0};
    auto dir = std::filesystem::temp_directory_path() /
               ("split-sdk-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
                std::to_string(n++));
    std::filesystem::create_directories(dir);
    return dir;
}

struct Logs {
    std::mutex mutex;
    std::vector<std::pair<split::LogLevel, std::string>> lines;

    bool Contains(const std::string& text) {
        std::lock_guard<std::mutex> lock(mutex);
        for (const auto& [_, line] : lines) {
            if (line.find(text) != std::string::npos) return true;
        }
        return false;
    }
};

// Localhost over a JSON file with f1 (on, set s1) and f2 (off, set s2).
split::server_side::Config MakeLocalhostConfig(const std::shared_ptr<Logs>& logs = std::make_shared<Logs>()) {
    const auto dir = MakeTempDir();
    const Json flags{{"ff",
                      {{"d", Json::array({MakeFlag("f1", "on", {"s1"}), MakeFlag("f2", "off", {"s2"}, "fallback")})},
                       {"s", -1},
                       {"t", 10}}},
                     {"rbs", {{"d", Json::array()}, {"s", -1}, {"t", -1}}}};
    std::ofstream(dir / "flags.json") << flags.dump();
    split::server_side::Config config;
    config.set_split_file((dir / "flags.json").string());
    config.set_segment_directory(dir.string());
    config.set_log_level(split::LogLevel::kDebug);  // every line, as before levels existed
    config.set_logger([logs](split::LogLevel level, const std::string& message) {
        std::lock_guard<std::mutex> lock(logs->mutex);
        logs->lines.emplace_back(level, message);
    });
    return config;
}

split::server_side::SplitFactory ReadyLocalhost(const split::server_side::Config& config) {
    split::server_side::SplitFactory factory("localhost", config);
    factory.BlockUntilReady(5s);
    return factory;
}

template <typename F>
bool WaitUntil(F ready) {
    for (int i = 0; i < 500; ++i) {
        if (ready()) return true;
        std::this_thread::sleep_for(10ms);
    }
    return false;
}

// Blocks every listener call until released.
struct Gate {
    std::mutex mutex;
    std::condition_variable changed;
    int entered = 0;
    bool released = false;
    std::vector<std::string> keys;

    split::ImpressionListener Listener() {
        return [this](const split::ImpressionData& data) {
            std::unique_lock<std::mutex> lock(mutex);
            ++entered;
            changed.notify_all();
            changed.wait(lock, [&] { return released; });
            keys.push_back(data.impression.key_name);
        };
    }
    void Release() {
        std::lock_guard<std::mutex> lock(mutex);
        released = true;
        changed.notify_all();
    }
    bool WaitEntered(int n) {
        std::unique_lock<std::mutex> lock(mutex);
        return changed.wait_for(lock, 5s, [&] { return entered >= n; });
    }
};

}  // namespace

// The two entry points share one handle type; the flavor can no longer be left to an optional field.
static_assert(std::is_same_v<split::server_side::SplitFactory, split::server_side::SplitFactory>);
static_assert(std::is_base_of_v<split::Factory, split::server_side::SplitFactory>);
static_assert(std::is_base_of_v<split::Factory, split::client_side::SplitFactory>);
static_assert(!std::is_constructible_v<split::client_side::SplitFactory, std::string>, "a device key is required");
static_assert(!std::is_constructible_v<split::Factory, std::string>, "Factory is not created directly");

SPLIT_TEST(server_side_factory_shares_the_factory_interface) {
    auto factory = ReadyLocalhost(MakeLocalhostConfig());
    const split::Factory& base = factory;
    CHECK(base.IsReady());
    CHECK(!base.IsDestroyed());
    factory.Destroy();
    CHECK(base.IsDestroyed());
}

SPLIT_TEST(sdk_config_defaults_and_sanitize_follow_python) {
    // The defaults live in the library: a default-constructed Config holds them.
    const split::server_side::Config config;
    const split::server_side::Settings& c = split::server_side::SettingsOf(config);
    CHECK(c.connection_timeout == 5000ms);
    CHECK(c.streaming_enabled && c.labels_enabled && c.ip_addresses_enabled);
    CHECK(!c.features_refresh_rate && !c.segments_refresh_rate && c.metrics_refresh_rate == 3600s);
    CHECK(c.impressions_bulk_size == 2000 && c.impressions_queue_size == 10000);
    CHECK(c.events_push_rate == 10s && c.events_bulk_size == 2000 && c.events_queue_size == 10000);
    CHECK(c.impressions_mode == split::ImpressionsMode::kOptimized && !c.localhost_refresh_enabled);

    split::core::Logs logs;
    auto s = SanitizeServer(c, "key", logs);
    CHECK(s.runtime.connect_timeout == 5s && s.runtime.read_timeout == 5s);
    CHECK(s.runtime.impressions_refresh_rate == 300s);
    CHECK(logs.empty());

    // The default is an ordinary value, not a marker: 1.5 s set on purpose is used as it is. It used to
    // be replaced by 5 s, because 1.5 s was the default and meant "unset".
    split::server_side::Config short_timeout;
    short_timeout.set_connection_timeout(1500ms);
    s = SanitizeServer(short_timeout, "key", logs);
    CHECK(s.runtime.connect_timeout == 1500ms && s.runtime.read_timeout == 1500ms);

    // The read timeout follows the connection timeout unless it is set on its own.
    split::server_side::Config split_timeouts;
    split_timeouts.set_connection_timeout(2s);
    split_timeouts.set_read_timeout(1500ms);
    s = SanitizeServer(split_timeouts, "key", logs);
    CHECK(s.runtime.connect_timeout == 2s && s.runtime.read_timeout == 1500ms);

    split::server_side::Config tuned;
    tuned.set_connection_timeout(800ms);
    tuned.set_metrics_refresh_rate(10s);
    tuned.set_impressions_mode(split::ImpressionsMode::kDebug);
    tuned.set_flag_filter(split::FlagFilter::BySets({"Set_A ", "bad set!", "b"}));
    s = SanitizeServer(tuned, "key", logs);
    CHECK(s.runtime.connect_timeout == 800ms && s.runtime.read_timeout == 800ms);
    CHECK(s.runtime.metrics_refresh_rate == 3600s);
    CHECK(s.runtime.impressions_refresh_rate == 60s);
    CHECK((s.runtime.flag_sets_filter == std::vector<std::string>{"b", "set_a"}));
    CHECK(s.runtime.telemetry_init.flag_sets_total == 3 && s.runtime.telemetry_init.flag_sets_invalid == 1);

    split::server_side::Config zero;
    zero.set_impressions_queue_size(0);
    zero.set_events_queue_size(0);
    split::core::Logs zero_logs;
    s = SanitizeServer(zero, "key", zero_logs);
    CHECK(s.runtime.impressions_queue_size == 10000 && s.runtime.events_queue_size == 10000);
    CHECK_EQ(zero_logs.size(), 2u);
}

SPLIT_TEST(sdk_flag_filter_by_sets_keeps_the_sets_and_is_optional_in_config) {
    CHECK(!split::server_side::SettingsOf(split::server_side::Config{}).flag_filter);
    const auto filter = split::FlagFilter::BySets({"b", "a"});
    CHECK((filter.sets() == std::vector<std::string>{"b", "a"}));
    CHECK(split::FlagFilter::BySets({}).sets().empty());

    // The service sees the same normalized sets as when the filter was a plain list; a missing filter sends none.
    split::server_side::Config config;
    split::core::Logs logs;
    CHECK(SanitizeServer(config, "key", logs).runtime.flag_sets_filter.empty());
    config.set_flag_filter(split::FlagFilter::BySets({"B", "a", "not valid!"}));
    const auto sanitized = SanitizeServer(config, "key", logs);
    CHECK((sanitized.runtime.flag_sets_filter == std::vector<std::string>{"a", "b"}));
    CHECK(sanitized.runtime.telemetry_init.flag_sets_total == 3 &&
          sanitized.runtime.telemetry_init.flag_sets_invalid == 1);

    // Consumer modes discard the filter with a warning.
    split::core::Logs consumer_logs;
    const auto consumer = SanitizeServer(config, "key", consumer_logs, true);
    CHECK(consumer.runtime.flag_sets_filter.empty());
    CHECK(!consumer_logs.empty());
}

// The client-side flavor never sends a machine name or IP address (personal data on a device), whatever
// ip_addresses_enabled, machine_name and machine_ip say. The server-side flavor honours them.
SPLIT_TEST(sdk_client_side_flavor_never_reports_the_host_and_the_server_side_flavor_honours_its_settings) {
    split::core::Logs logs;
    // client_side::Config has no ip_addresses_enabled, machine_name or machine_ip to set.
    const auto device = SanitizeClient(split::client_side::Config{}, "key", logs, "device-1");
    CHECK(!device.runtime.ip_addresses_enabled);
    CHECK(!device.runtime.machine_name && !device.runtime.machine_ip);
    const auto metadata = split::runtime::SdkMetadata::FromConfig(device.runtime);
    CHECK_EQ(metadata.machine_name, std::string("NA"));
    CHECK_EQ(metadata.machine_ip, std::string("NA"));
    CHECK_EQ(metadata.headers().size(), static_cast<std::size_t>(1));

    split::server_side::Config config;
    CHECK(split::server_side::SettingsOf(config).ip_addresses_enabled);
    config.set_machine_name("host");
    config.set_machine_ip("10.0.0.1");
    const auto server = split::detail::Sanitize(
        split::detail::ServerSideEdition(), split::server_side::SettingsOf(config),
        split::detail::ServerProductConfig(split::server_side::SettingsOf(config)), "key", logs);
    CHECK(server.runtime.ip_addresses_enabled);
    CHECK_EQ(*server.runtime.machine_ip, std::string("10.0.0.1"));
    CHECK_EQ(*server.runtime.machine_name, std::string("host"));
}

SPLIT_TEST(sdk_polling_default_is_60s_on_both_flavors_and_an_explicit_value_wins) {
    split::core::Logs logs;
    const split::server_side::Config unset;
    auto server = SanitizeServer(unset, "key", logs);
    CHECK(server.runtime.features_refresh_rate == 60s && server.runtime.segments_refresh_rate == 60s);
    auto device = SanitizeClient(unset, "key", logs, "device-1");
    CHECK(device.runtime.features_refresh_rate == 60s && device.runtime.segments_refresh_rate == 60s);

    // 30 s is a legitimate explicit choice on a device; it must not be mistaken for "unset".
    split::server_side::Config explicit_rates;
    explicit_rates.set_features_refresh_rate(30s);
    explicit_rates.set_segments_refresh_rate(45s);
    device = SanitizeClient(explicit_rates, "key", logs, "device-1");
    CHECK(device.runtime.features_refresh_rate == 30s && device.runtime.segments_refresh_rate == 45s);
}

SPLIT_TEST(sdk_impressions_minimum_applies_to_the_server_side_flavor_only) {
    split::server_side::Config short_period;
    short_period.set_impressions_refresh_rate(2s);
    split::core::Logs logs;
    const auto server = SanitizeServer(short_period, "key", logs);
    CHECK(server.runtime.impressions_refresh_rate == 60s);
    const auto device = SanitizeClient(short_period, "key", logs, "device-1");
    CHECK(device.runtime.impressions_refresh_rate == 2s);

    split::server_side::Config zero;
    zero.set_impressions_refresh_rate(0s);
    const auto device_zero = SanitizeClient(zero, "key", logs, "device-1");
    CHECK(device_zero.runtime.impressions_refresh_rate == 300s);
}

// The listener is application code that sees keys and attributes: a throwing listener is reported, never its text.
SPLIT_TEST(sdk_a_throwing_impression_listener_is_logged_without_its_message) {
    std::atomic<int> calls{0};
    auto logs = std::make_shared<Logs>();
    auto config = MakeLocalhostConfig(logs);
    config.set_impression_listener([&](const split::ImpressionData&) {
        ++calls;
        throw std::runtime_error("listener-secret user-1");
    });
    auto factory = ReadyLocalhost(config);
    factory.client().GetTreatment("user-1", "f1");
    factory.client().GetTreatment("user-2", "f1");
    factory.Destroy();
    CHECK_EQ(calls.load(), 2);
    CHECK(logs->Contains("Impression listener raised an exception"));
    CHECK(!logs->Contains("listener-secret"));
}

SPLIT_TEST(sdk_zero_impressions_queue_size_keeps_the_listener_working) {
    std::atomic<int> seen{0};
    auto logs = std::make_shared<Logs>();
    auto config = MakeLocalhostConfig(logs);
    config.set_impressions_queue_size(0);
    config.set_impression_listener([&](const split::ImpressionData&) { ++seen; });
    auto factory = ReadyLocalhost(config);
    factory.client().GetTreatment("user-1", "f1");
    factory.Destroy();
    CHECK_EQ(seen.load(), 1);
    CHECK(logs->Contains("impressionsQueueSize must be greater than 0"));
}

SPLIT_TEST(sdk_invalid_sdk_key_is_rejected) {
    bool threw = false;
    try {
        split::server_side::SplitFactory factory("", MakeLocalhostConfig());
    } catch (const split::SdkError& e) {
        threw = e.kind() == split::SdkError::Kind::kInvalidSdkKey;
    }
    CHECK(threw);
}

SPLIT_TEST(sdk_try_create_returns_the_factory_and_never_throws) {
    // Success: the same factory the constructor builds.
    auto created = split::server_side::SplitFactory::TryCreate("localhost", MakeLocalhostConfig());
    CHECK(created.ok() && static_cast<bool>(created) && !created.error);
    created.value->BlockUntilReady(5s);
    CHECK_EQ(created.value->client().GetTreatment("user-1", "f1"), "on");
    created.value->Destroy();

    // Failure: whatever the constructor throws comes back as the error, with the same kind.
    const auto empty_key = split::server_side::SplitFactory::TryCreate("", MakeLocalhostConfig());
    CHECK(!empty_key.ok() && !empty_key.value && empty_key.error);
    CHECK(empty_key.error->kind() == split::SdkError::Kind::kInvalidSdkKey);
    CHECK(std::string(empty_key.error->what()).find("sdk_key") != std::string::npos);

    auto missing = MakeLocalhostConfig();
    missing.set_split_file((MakeTempDir() / "missing.yaml").string());
    const auto unreadable = split::server_side::SplitFactory::TryCreate("localhost", missing);
    CHECK(!unreadable.ok());
    CHECK(unreadable.error->kind() == split::SdkError::Kind::kLocalhost);
    // A failed creation leaves no live factory behind.
    CHECK_EQ(split::detail::ActiveFactories("localhost"), 0u);

    // The key and the same inputs give the same answer through the constructor and TryCreate.
    bool threw = false;
    try {
        split::server_side::SplitFactory factory("", MakeLocalhostConfig());
    } catch (const split::SdkError& e) {
        threw = e.kind() == empty_key.error->kind();
    }
    CHECK(threw);
}

SPLIT_TEST(sdk_try_create_turns_unexpected_exceptions_into_start_errors) {
    using split::SdkError;
    // An SdkError is passed on as it is.
    auto same = split::detail::TryCreate<int>([]() -> int { throw SdkError(SdkError::Kind::kStorage, "store down"); });
    CHECK(!same.ok() && same.error->kind() == SdkError::Kind::kStorage);
    CHECK_EQ(std::string(same.error->what()), std::string("store down"));
    // Anything else, however it is thrown, becomes kStart and does not escape.
    auto std_error = split::detail::TryCreate<int>([]() -> int { throw std::runtime_error("boom"); });
    CHECK(!std_error.ok() && std_error.error->kind() == SdkError::Kind::kStart);
    CHECK(std::string(std_error.error->what()).find("boom") != std::string::npos);
    auto no_memory = split::detail::TryCreate<int>([]() -> int { throw std::bad_alloc(); });
    CHECK(!no_memory.ok() && no_memory.error->kind() == SdkError::Kind::kStart);
    auto not_an_exception = split::detail::TryCreate<int>([]() -> int { throw 42; });
    CHECK(!not_an_exception.ok() && not_an_exception.error->kind() == SdkError::Kind::kStart);
    auto fine = split::detail::TryCreate<int>([] { return 7; });
    CHECK(fine.ok() && *fine.value == 7 && !fine.error);
}

SPLIT_TEST(sdk_unreadable_localhost_yaml_fails_to_start) {
    auto config = MakeLocalhostConfig();
    config.set_split_file((MakeTempDir() / "missing.yaml").string());
    bool threw = false;
    try {
        split::server_side::SplitFactory factory("localhost", config);
    } catch (const split::SdkError& e) {
        threw = e.kind() == split::SdkError::Kind::kLocalhost;
    }
    CHECK(threw);
    CHECK_EQ(split::detail::ActiveFactories("localhost"), 0u);
}

SPLIT_TEST(sdk_localhost_client_evaluates_and_tracks) {
    auto factory = ReadyLocalhost(MakeLocalhostConfig());
    auto client = factory.client();
    CHECK_EQ(client.GetTreatment("user-1", "f1"), "on");
    const auto with_config = client.GetTreatmentWithConfig(split::Key("user-1", "bucket"), "f1");
    CHECK((with_config == split::TreatmentWithConfig{"on", std::string("{\"color\":\"blue\"}")}));

    const auto details = split::detail::DetailsAccess::Get(client, "user-1", "f1");
    CHECK(details.label == std::optional<std::string>("default rule"));
    CHECK(details.change_number == std::optional<std::int64_t>(10));
    CHECK(!details.error);
    const auto missing = split::detail::DetailsAccess::Get(client, "user-1", "nope");
    CHECK_EQ(missing.treatment, "control");
    CHECK(missing.label == std::optional<std::string>("definition not found"));
    CHECK(missing.error == split::EvaluationError::kFlagNotFound);
    const auto invalid = split::detail::DetailsAccess::Get(client, "", "f1");
    CHECK(invalid.treatment == "control" && invalid.error == split::EvaluationError::kInvalidInput);

    CHECK((client.GetTreatments("user-1", {"f1", "f2"}) == split::Treatments{{"f1", "on"}, {"f2", "off"}}));
    CHECK_EQ(client.GetTreatmentsWithConfig("user-1", {"f2"})["f2"].treatment, "off");
    CHECK((client.GetTreatmentsByFlagSet("user-1", "s1") == split::Treatments{{"f1", "on"}}));
    CHECK_EQ(client.GetTreatmentsByFlagSets("user-1", {"s1", "s2"}).size(), 2u);
    CHECK_EQ(client.GetTreatmentsWithConfigByFlagSet("user-1", "s2")["f2"].treatment, "off");
    CHECK_EQ(client.GetTreatmentsWithConfigByFlagSets("user-1", {"s1"})["f1"].treatment, "on");

    split::Attributes attributes{
        {"plan", std::string("premium")}, {"age", std::int64_t(30)}, {"tags", std::vector<std::string>{"a"}}};
    CHECK_EQ(client.GetTreatment("user-1", "f1", attributes), "on");
    // The same call with the attributes inline, and with an empty value standing for none.
    CHECK_EQ(client.GetTreatment("user-1", "f1", {{"plan", std::string("premium")}, {"age", std::int64_t(30)}}), "on");
    CHECK_EQ(client.GetTreatment("user-1", "f1", {}), client.GetTreatment("user-1", "f1"));
    CHECK_EQ(client.GetTreatments("user-1", {"f1"}, {})["f1"], "on");

    CHECK(client.Track("user-1", "user", "checkout", 1.5));
    CHECK(!client.Track("user-1", "user", ""));
    const split::Properties props{{"source", std::string("test")}, {"n", 2.5}, {"none", nullptr}};
    CHECK(client.Track("user-1", "user", "checkout", std::nullopt, props));
    // Properties inline, and an empty value standing for none.
    CHECK(client.Track("user-1", "user", "checkout", 2.0, {{"source", std::string("inline")}}));
    CHECK(client.Track("user-1", "user", "checkout", std::nullopt, {}));
    factory.Destroy();
}

SPLIT_TEST(sdk_empty_attributes_are_absent_from_the_impression_listener) {
    std::mutex mutex;
    std::vector<split::ImpressionData> seen;
    auto config = MakeLocalhostConfig();
    config.set_impression_listener([&](const split::ImpressionData& data) {
        std::lock_guard<std::mutex> lock(mutex);
        seen.push_back(data);
    });
    auto factory = ReadyLocalhost(config);
    CHECK_EQ(factory.client().GetTreatment("user-1", "f1", {}), "on");
    CHECK(factory.client().Track("user-1", "user", "checkout", std::nullopt, {}));
    factory.Destroy();

    std::lock_guard<std::mutex> lock(mutex);
    CHECK_EQ(seen.size(), static_cast<std::size_t>(1));
    if (!seen.empty()) CHECK(!seen[0].attributes.has_value());
}

SPLIT_TEST(sdk_track_rejects_a_value_that_is_not_a_finite_number) {
    auto factory = ReadyLocalhost(MakeLocalhostConfig());
    auto client = factory.client();
    for (double bad :
         {std::nan(""), std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()}) {
        CHECK(!client.Track("user-1", "user", "checkout", bad));
    }
    for (double good : {0.0, -1.5, 42.5, std::numeric_limits<double>::max()}) {
        CHECK(client.Track("user-1", "user", "checkout", good));
    }
    factory.Destroy();
}

SPLIT_TEST(sdk_destroyed_factory_returns_control) {
    auto factory = ReadyLocalhost(MakeLocalhostConfig());
    auto client = factory.client();
    factory.Destroy();
    factory.Destroy();
    CHECK(factory.IsDestroyed());
    CHECK_EQ(client.GetTreatment("user-1", "f1"), "control");
    CHECK(split::detail::DetailsAccess::Get(client, "user-1", "f1").error == split::EvaluationError::kNotReady);
    for (const auto& [_, t] : client.GetTreatments("user-1", {"f1"})) CHECK_EQ(t, "control");
    CHECK(!client.Track("user-1", "user", "checkout"));
    CHECK(factory.manager().Names().empty());
    CHECK(!factory.manager().Split("f1"));
}

SPLIT_TEST(sdk_fallback_treatment_replaces_control) {
    auto config = MakeLocalhostConfig();
    config.set_fallback_treatment("fb");
    config.set_flag_fallback_treatment("nope2", "fb2", std::string("{}"));
    auto factory = ReadyLocalhost(config);
    CHECK_EQ(factory.client().GetTreatment("user-1", "nope"), "fb");
    const auto t = factory.client().GetTreatmentWithConfig("user-1", "nope2");
    CHECK(t.treatment == "fb2" && t.config == std::optional<std::string>("{}"));
    factory.Destroy();
}

SPLIT_TEST(sdk_block_until_ready_timeout_is_recorded_and_fires_event) {
    auto logs = std::make_shared<Logs>();
    split::server_side::Config config = MakeLocalhostConfig(logs);
    config.set_split_proxy("http://127.0.0.1:9");
    config.set_streaming_enabled(false);
    config.set_flush_timeout(100ms);
    auto inner = split::detail::Inner::Create(
        split::detail::ServerSideEdition(), "timeout-test-key", split::server_side::SettingsOf(config),
        split::detail::ServerProductConfig(split::server_side::SettingsOf(config)), std::nullopt);
    std::mutex mutex;
    std::vector<split::SdkEvent> events;
    inner->On(split::SdkEvent::kSdkReadyTimedOut, [&](split::SdkEvent e, const split::EventMetadata*) {
        std::lock_guard<std::mutex> lock(mutex);
        events.push_back(e);
    });
    bool timed_out = false;
    try {
        inner->BlockUntilReady(100ms);
    } catch (const split::SdkError& e) {
        timed_out = e.kind() == split::SdkError::Kind::kTimeout &&
                    std::string(e.what()) == "SDK Initialization: time of 0.1 exceeded";
    }
    CHECK(timed_out);
    CHECK(WaitUntil([&] {
        std::lock_guard<std::mutex> lock(mutex);
        return events.size() == 1;
    }));
    CHECK_EQ(inner->Treatment(split::core::Method::kTreatment, "user-1", "f1", nullptr, nullptr).treatment, "control");
    const auto stats = inner->telemetry().ConfigStats(ServerRuntimeConfig("x"));
    CHECK_EQ(stats["bT"].get<std::int64_t>(), 1);
    CHECK_EQ(stats["nR"].get<std::int64_t>(), 1);
    CHECK(!inner->status().ready);
    inner->Destroy();
}

// Destroy() wakes a caller blocked in BlockUntilReady() at once, instead of leaving it to wait out its timeout.
SPLIT_TEST(sdk_destroy_wakes_a_caller_blocked_in_block_until_ready) {
    split::server_side::Config config = MakeLocalhostConfig();
    config.set_split_proxy("http://127.0.0.1:9");
    config.set_streaming_enabled(false);
    config.set_flush_timeout(100ms);
    auto inner = split::detail::Inner::Create(
        split::detail::ServerSideEdition(), "wake-test-key", split::server_side::SettingsOf(config),
        split::detail::ServerProductConfig(split::server_side::SettingsOf(config)), std::nullopt);
    std::atomic<bool> started{false};
    std::atomic<bool> returned{false};
    std::optional<split::SdkError::Kind> kind;
    std::thread waiter([&] {
        started = true;
        try {
            // Long enough that only a wake-up from Destroy() ends it within the 5 seconds checked below; short
            // enough that a failing run does not hang.
            inner->BlockUntilReady(8s);
        } catch (const split::SdkError& e) {
            kind = e.kind();
        }
        returned = true;
    });
    CHECK(WaitUntil([&] { return started.load(); }));
    std::this_thread::sleep_for(200ms);
    CHECK(!returned.load());
    const auto before = std::chrono::steady_clock::now();
    inner->Destroy();
    const bool woke = WaitUntil([&] { return returned.load(); });
    const auto took = std::chrono::steady_clock::now() - before;
    waiter.join();
    CHECK(woke);
    CHECK(took < 5s);
    CHECK(kind == std::optional<split::SdkError::Kind>(split::SdkError::Kind::kStart));
}

SPLIT_TEST(sdk_ready_event_and_impression_listener) {
    std::mutex mutex;
    std::vector<split::ImpressionData> seen;
    std::vector<split::SdkEvent> events;
    auto config = MakeLocalhostConfig();
    config.set_impression_listener([&](const split::ImpressionData& data) {
        std::lock_guard<std::mutex> lock(mutex);
        seen.push_back(data);
    });
    split::server_side::SplitFactory factory("localhost", config);
    factory.client().On(split::SdkEvent::kSdkReady, [&](split::SdkEvent e, const split::EventMetadata* meta) {
        std::lock_guard<std::mutex> lock(mutex);
        events.push_back(e);
        // Localhost definitions do not come from Harness through this process: not an initial load, no timestamp.
        CHECK(meta != nullptr);
        if (meta != nullptr) {
            CHECK(!meta->initial_cache_load);
            CHECK(!meta->last_update_timestamp.has_value());
        }
    });
    CHECK(WaitUntil([&] {
        std::lock_guard<std::mutex> lock(mutex);
        return events.size() == 1;
    }));

    const split::Attributes attributes{{"plan", std::string("premium")}};
    split::EvaluationOptions options;
    options.properties = split::Properties{{"source", std::string("test")}};
    factory.client().GetTreatment("user-1", "f1", attributes, options);
    factory.Destroy();

    std::lock_guard<std::mutex> lock(mutex);
    CHECK_EQ(seen.size(), 1u);
    if (seen.size() != 1) return;
    CHECK(seen[0].impression.feature == "f1" && seen[0].impression.treatment == "on");
    CHECK(seen[0].impression.properties == std::optional<std::string>("{\"source\": \"test\"}"));
    CHECK(seen[0].attributes == std::optional<split::Attributes>(attributes));
    CHECK_EQ(seen[0].sdk_language_version, std::string(split::ServerSideSdkVersion()));
    CHECK(!seen[0].instance_id.empty());
}

// A temporary can be passed inline, and each by-reference overload reaches the evaluator with the same attributes,
// options and properties the pointer form would pass.
SPLIT_TEST(sdk_attributes_and_options_can_be_passed_by_reference) {
    std::mutex mutex;
    std::vector<split::ImpressionData> seen;
    auto config = MakeLocalhostConfig();
    config.set_impression_listener([&](const split::ImpressionData& data) {
        std::lock_guard<std::mutex> lock(mutex);
        seen.push_back(data);
    });
    split::server_side::SplitFactory factory("localhost", config);
    CHECK(split_test::Ready(factory, 10s));
    const auto client = factory.client();

    CHECK_EQ(client.GetTreatment("user-1", "f1", {{"plan", "pro"}}), "on");
    split::EvaluationOptions options;
    options.properties = split::Properties{{"source", std::string("test")}};
    CHECK_EQ(client.GetTreatment("user-1", "f1", split::Attributes{{"n", std::int64_t(2)}}, options), "on");
    CHECK((client.GetTreatments("user-1", {"f1", "f2"}, {{"n", std::int64_t(3)}}) ==
           split::Treatments{{"f1", "on"}, {"f2", "off"}}));
    CHECK(client.Track("user-1", "user", "checkout", 1.5, split::Properties{{"source", std::string("test")}}));
    factory.Destroy();

    std::lock_guard<std::mutex> lock(mutex);
    CHECK_EQ(seen.size(), 4u);
    if (seen.size() != 4) return;
    CHECK(seen[0].attributes == std::optional<split::Attributes>(split::Attributes{{"plan", std::string("pro")}}));
    CHECK(seen[1].attributes == std::optional<split::Attributes>(split::Attributes{{"n", std::int64_t(2)}}));
    CHECK(seen[1].impression.properties == std::optional<std::string>("{\"source\": \"test\"}"));
    CHECK(seen[2].attributes == std::optional<split::Attributes>(split::Attributes{{"n", std::int64_t(3)}}));
    CHECK(seen[3].attributes == std::optional<split::Attributes>(split::Attributes{{"n", std::int64_t(3)}}));
}

SPLIT_TEST(sdk_registering_after_ready_calls_each_handler_once) {
    auto factory = ReadyLocalhost(MakeLocalhostConfig());
    std::atomic<int> calls{0};
    factory.client().On(split::SdkEvent::kSdkReady, [&](split::SdkEvent, const split::EventMetadata*) { ++calls; });
    factory.client().On(split::SdkEvent::kSdkReady,
                        [&](split::SdkEvent, const split::EventMetadata*) { calls += 100; });
    CHECK(WaitUntil([&] { return calls.load() >= 101; }));
    std::this_thread::sleep_for(50ms);
    // Both handlers are kept; each is called exactly once.
    CHECK_EQ(calls.load(), 101);
    factory.Destroy();
}

SPLIT_TEST(sdk_empty_handler_is_ignored_and_does_not_take_a_slot) {
    auto logs = std::make_shared<Logs>();
    auto factory = ReadyLocalhost(MakeLocalhostConfig(logs));
    std::atomic<int> calls{0};
    factory.client().On(split::SdkEvent::kSdkReady, nullptr);
    factory.client().On(split::SdkEvent::kSdkReady, [&](split::SdkEvent, const split::EventMetadata*) { ++calls; });
    CHECK(WaitUntil([&] { return calls.load() == 1; }));
    CHECK(logs->Contains("SdkReady event handler is empty"));
    factory.Destroy();
}

SPLIT_TEST(sdk_localhost_refresh_fires_sdk_update_with_the_changed_flags) {
    auto config = MakeLocalhostConfig();
    config.set_localhost_refresh_enabled(true);
    config.set_features_refresh_rate(20ms);
    config.set_segments_refresh_rate(20ms);
    auto factory = ReadyLocalhost(config);
    std::mutex mutex;
    std::vector<std::set<std::string>> updates;
    factory.client().On(split::SdkEvent::kSdkUpdate, [&](split::SdkEvent, const split::EventMetadata* meta) {
        std::lock_guard<std::mutex> lock(mutex);
        if (meta && meta->type == split::EventMetadata::Type::kFlagUpdate) updates.push_back(meta->names);
    });
    std::this_thread::sleep_for(50ms);
    const Json flags{{"ff", {{"d", Json::array({MakeFlag("f3", "on", {})})}, {"s", 10}, {"t", 20}}},
                     {"rbs", {{"d", Json::array()}, {"s", -1}, {"t", -1}}}};
    std::ofstream(split::server_side::SettingsOf(config).split_file) << flags.dump();
    CHECK(WaitUntil([&] {
        std::lock_guard<std::mutex> lock(mutex);
        return !updates.empty();
    }));
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (!updates.empty()) CHECK((updates[0] == std::set<std::string>{"f3"}));
    }
    CHECK_EQ(factory.client().GetTreatment("user-1", "f3"), "on");
    factory.Destroy();
}

SPLIT_TEST(sdk_manager_exposes_split_views) {
    auto factory = ReadyLocalhost(MakeLocalhostConfig());
    auto manager = factory.manager();
    CHECK((manager.Names() == std::vector<std::string>{"f1", "f2"}));
    CHECK_EQ(manager.Splits().size(), 2u);
    const auto view = manager.Split("f1");
    CHECK(view.has_value());
    if (!view) return;
    CHECK_EQ(view->traffic_type, "user");
    CHECK((view->treatments == std::vector<std::string>{"off", "on"}));
    CHECK((view->configs == std::map<std::string, std::string>{{"on", "{\"color\":\"blue\"}"}}));
    CHECK((view->sets == std::vector<std::string>{"s1"}));
    CHECK(view->default_treatment == "off" && view->change_number == 10);
    CHECK(!view->killed && !view->impressions_disabled && view->prerequisites.empty());
    const auto with_default_outside_conditions = manager.Split("f2");
    CHECK(with_default_outside_conditions.has_value());
    if (with_default_outside_conditions) {
        CHECK((with_default_outside_conditions->treatments == std::vector<std::string>{"fallback", "off"}));
    }
    CHECK(!manager.Split("nope"));
    factory.Destroy();
}

SPLIT_TEST(sdk_registry_counts_factories_per_key) {
    auto logs = std::make_shared<Logs>();
    auto config = MakeLocalhostConfig(logs);
    {
        split::server_side::SplitFactory a("localhost", config);
        split::server_side::SplitFactory b("localhost", config);
        CHECK_EQ(split::detail::ActiveFactories("localhost"), 2u);
        CHECK(logs->Contains("You already have 1 factory with this SDK Key"));
        a.Destroy();
        a.Destroy();
        CHECK_EQ(split::detail::ActiveFactories("localhost"), 1u);
    }
    CHECK_EQ(split::detail::ActiveFactories("localhost"), 0u);
}

SPLIT_TEST(sdk_destroy_releases_handlers_that_hold_a_client) {
    std::weak_ptr<int> alive;
    std::weak_ptr<split::server_side::SplitFactory> held;
    {
        auto factory = ReadyLocalhost(MakeLocalhostConfig());
        auto client = factory.client();
        auto token = std::make_shared<int>(1);
        auto self = std::make_shared<split::server_side::SplitFactory>(factory);
        alive = token;
        held = self;
        client.On(split::SdkEvent::kSdkUpdate, [client, token](split::SdkEvent, const split::EventMetadata*) {});
        client.On(split::SdkEvent::kSdkReady, [self](split::SdkEvent, const split::EventMetadata*) {});
        CHECK_EQ(split::detail::ActiveFactories("localhost"), 1u);
        factory.Destroy();
        CHECK_EQ(split::detail::ActiveFactories("localhost"), 0u);
    }
    CHECK(WaitUntil([&] { return alive.expired() && held.expired(); }));
}

SPLIT_TEST(sdk_full_listener_lane_drops_impressions_and_keeps_control) {
    Gate gate;
    auto logs = std::make_shared<Logs>();
    auto config = MakeLocalhostConfig(logs);
    config.set_impression_listener(gate.Listener());
    config.set_impressions_queue_size(2);
    config.set_flush_timeout(200ms);
    auto inner = split::detail::Inner::Create(
        split::detail::ServerSideEdition(), "localhost", split::server_side::SettingsOf(config),
        split::detail::ServerProductConfig(split::server_side::SettingsOf(config)), std::nullopt);
    inner->BlockUntilReady(5s);
    const auto eval = [&](const std::string& key) {
        return inner->Treatment(split::core::Method::kTreatment, key, "f1", nullptr, nullptr).treatment;
    };
    eval("user-1");
    CHECK(gate.WaitEntered(1));
    eval("user-2");
    eval("user-3");
    const auto started = std::chrono::steady_clock::now();
    CHECK_EQ(eval("user-4"), "on");
    CHECK_EQ(eval("user-5"), "on");
    CHECK(std::chrono::steady_clock::now() - started < 500ms);
    CHECK_EQ(inner->dispatcher().ListenerDrops(), 2u);
    CHECK(logs->Contains("the impression listener queue is full; 1 impressions were dropped"));

    std::atomic<int> updates{0};
    inner->On(split::SdkEvent::kSdkUpdate, [&](split::SdkEvent, const split::EventMetadata*) { ++updates; });
    inner->dispatcher().Notify(split::core::SdkInternalEvent::kFlagsUpdated);
    gate.Release();
    CHECK(WaitUntil([&] { return updates.load() == 1; }));
    inner->Destroy();
    std::lock_guard<std::mutex> lock(gate.mutex);
    CHECK((gate.keys == std::vector<std::string>{"user-1", "user-2", "user-3"}));
}

SPLIT_TEST(sdk_stuck_listener_does_not_block_destroy) {
    auto gate = std::make_shared<Gate>();
    auto config = MakeLocalhostConfig();
    config.set_impression_listener([gate](const split::ImpressionData& d) { gate->Listener()(d); });
    config.set_flush_timeout(300ms);
    auto inner = split::detail::Inner::Create(
        split::detail::ServerSideEdition(), "localhost", split::server_side::SettingsOf(config),
        split::detail::ServerProductConfig(split::server_side::SettingsOf(config)), std::nullopt);
    inner->BlockUntilReady(5s);
    inner->Treatment(split::core::Method::kTreatment, "user-1", "f1", nullptr, nullptr);
    CHECK(gate->WaitEntered(1));
    const auto started = std::chrono::steady_clock::now();
    inner->Destroy();
    const auto elapsed = std::chrono::steady_clock::now() - started;
    CHECK(inner->dispatcher().abandoned());
    CHECK(elapsed < 1800ms);
    CHECK(elapsed >= 250ms);
    // Lets the abandoned thread finish; the shared gate outlives this test.
    gate->Release();
}

SPLIT_TEST(sdk_destroy_delivers_queued_impressions_before_stopping) {
    Gate gate;
    auto config = MakeLocalhostConfig();
    config.set_impression_listener(gate.Listener());
    config.set_impressions_queue_size(5);
    config.set_flush_timeout(2s);
    auto inner = split::detail::Inner::Create(
        split::detail::ServerSideEdition(), "localhost", split::server_side::SettingsOf(config),
        split::detail::ServerProductConfig(split::server_side::SettingsOf(config)), std::nullopt);
    inner->BlockUntilReady(5s);
    for (const char* key : {"user-1", "user-2", "user-3"}) {
        inner->Treatment(split::core::Method::kTreatment, key, "f1", nullptr, nullptr);
        if (std::string(key) == "user-1") CHECK(gate.WaitEntered(1));
    }
    std::thread releaser([&] {
        std::this_thread::sleep_for(50ms);
        gate.Release();
    });
    const auto started = std::chrono::steady_clock::now();
    inner->Destroy();
    releaser.join();
    CHECK(std::chrono::steady_clock::now() - started < 2s);
    CHECK(!inner->dispatcher().abandoned());
    std::lock_guard<std::mutex> lock(gate.mutex);
    CHECK((gate.keys == std::vector<std::string>{"user-1", "user-2", "user-3"}));
}

#ifndef _WIN32
#include "mock_server.hpp"

SPLIT_TEST(sdk_standalone_syncs_evaluates_and_flushes_on_destroy) {
    split_test::MockServer server([](const split_test::Request& r) -> split_test::Response {
        if (r.path.size() >= 13 && r.path.compare(r.path.size() - 13, 13, "/splitChanges") == 0) {
            const bool first = r.Param("since") == "-1";
            const Json flags = first ? Json::array({MakeFlag("f1", "on", {"s1"})}) : Json::array();
            const std::int64_t s = first ? -1 : 10;
            return {200, Json{{"ff", {{"d", flags}, {"s", s}, {"t", 10}}},
                              {"rbs", {{"d", Json::array()}, {"s", -1}, {"t", -1}}}}
                             .dump()};
        }
        return {200, ""};
    });
    auto logs = std::make_shared<Logs>();
    auto config = MakeLocalhostConfig(logs);
    config.set_split_proxy(server.Url());
    config.set_streaming_enabled(false);
    config.set_impressions_mode(split::ImpressionsMode::kDebug);
    config.set_machine_ip("10.0.0.1");
    {
        split::server_side::SplitFactory factory("standalone-test-key", config);
        factory.BlockUntilReady(5s);
        CHECK(factory.IsReady());
        CHECK(WaitUntil([&] { return factory.status().mode == split::SyncMode::kPolling; }));
        const auto status = factory.status();
        CHECK(status.ready && status.last_flags_sync_ms > 0);
        auto client = factory.client();
        CHECK_EQ(client.GetTreatment("user-1", "f1"), "on");
        CHECK((client.GetTreatmentsByFlagSet("user-1", "s1") == split::Treatments{{"f1", "on"}}));
        CHECK(client.Track("user-1", "user", "checkout", 2.0));
        CHECK(client.Track("user-1", "nope", "checkout"));
        CHECK((factory.manager().Names() == std::vector<std::string>{"f1"}));
        factory.Destroy();
    }
    const auto impressions = server.Requests("/api/testImpressions/bulk");
    CHECK_EQ(impressions.size(), 1u);
    if (!impressions.empty()) {
        const auto body = Json::parse(impressions[0].body);
        CHECK_EQ(body[0]["f"].get<std::string>(), "f1");
        CHECK_EQ(impressions[0].header("authorization"), "Bearer standalone-test-key");
        CHECK_EQ(impressions[0].header("splitsdkmachineip"), "10.0.0.1");
    }
    const auto events = server.Requests("/api/events/bulk");
    CHECK_EQ(events.size(), 1u);
    if (!events.empty()) CHECK_EQ(Json::parse(events[0].body).size(), 2u);
    CHECK(logs->Contains("does not have any corresponding Feature flags"));
}
#endif
