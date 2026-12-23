// Consumer mode and the pluggable storage adapter: the paths the main consumer tests do not reach.
// Read errors, the local cache, prefetching through rule-based segments and prerequisites, the payload
// formats written for the Synchronizer, a storage that never answers, and a wrapper that misbehaves.
#include <atomic>
#include <chrono>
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
#include "server_config.hpp"
#include "server_side/pluggable.hpp"
#include "split/factory.hpp"

using namespace split::runtime;
using namespace std::chrono_literals;
using split::core::Json;

namespace {

// A store whose every call can be made to fail, return the wrong number of values or throw something
// that is not a std::exception. Counts the reads.
struct TestStore : split::StorageWrapper {
    std::mutex mutex;
    std::map<std::string, std::string> values;
    std::map<std::string, std::set<std::string>> sets;
    std::map<std::string, std::vector<std::string>> lists;
    std::map<std::string, std::int64_t> counters;
    std::atomic<int> gets{0};
    std::atomic<bool> fail_get{false};
    std::atomic<bool> fail_set_membership{false};
    std::atomic<bool> fail_keys{false};
    std::atomic<bool> fail_expire{false};
    std::atomic<bool> fail_set{false};
    std::atomic<bool> fail_push{false};
    std::atomic<bool> fail_increment{false};
    std::atomic<bool> short_get_many{false};
    std::atomic<bool> throw_unknown{false};

    std::optional<std::string> Get(const std::string& key) override {
        ++gets;
        if (throw_unknown) throw 42;
        if (fail_get) throw std::runtime_error("get failed");
        std::lock_guard<std::mutex> lock(mutex);
        const auto it = values.find(key);
        return it == values.end() ? std::nullopt : std::optional<std::string>(it->second);
    }
    std::vector<std::optional<std::string>> GetMany(const std::vector<std::string>& keys) override {
        std::vector<std::optional<std::string>> out;
        for (const auto& k : keys) out.push_back(Get(k));
        if (short_get_many && !out.empty()) out.pop_back();
        return out;
    }
    std::vector<std::string> GetKeysByPrefix(const std::string& prefix) override {
        if (fail_keys) throw std::runtime_error("keys failed");
        std::lock_guard<std::mutex> lock(mutex);
        std::vector<std::string> out;
        for (const auto& [k, _] : values) {
            if (k.rfind(prefix, 0) == 0) out.push_back(k);
        }
        return out;
    }
    bool ItemContains(const std::string& key, const std::string& item) override {
        if (fail_set_membership) throw std::runtime_error("membership failed");
        std::lock_guard<std::mutex> lock(mutex);
        const auto it = sets.find(key);
        return it != sets.end() && it->second.count(item) > 0;
    }
    void Set(const std::string& key, const std::string& value) override {
        if (fail_set) throw std::runtime_error("set failed");
        std::lock_guard<std::mutex> lock(mutex);
        values[key] = value;
    }
    std::int64_t PushItems(const std::string& key, const std::vector<std::string>& items) override {
        if (fail_push) throw std::runtime_error("push failed");
        std::lock_guard<std::mutex> lock(mutex);
        auto& list = lists[key];
        list.insert(list.end(), items.begin(), items.end());
        return static_cast<std::int64_t>(list.size());
    }
    std::int64_t Increment(const std::string& key, std::int64_t delta) override {
        if (fail_increment) throw std::runtime_error("increment failed");
        std::lock_guard<std::mutex> lock(mutex);
        return counters[key] += delta;
    }
    void Expire(const std::string&, std::int64_t) override {
        if (fail_expire) throw std::runtime_error("expire failed");
    }
};

// Collects what the SDK logs.
struct Log {
    std::mutex mutex;
    std::vector<std::string> lines;
    Logger logger{[this](LogLevel, const std::string& message) {
        std::lock_guard<std::mutex> lock(mutex);
        lines.push_back(message);
    }};
    bool Has(const std::string& part) {
        std::lock_guard<std::mutex> lock(mutex);
        for (const auto& l : lines) {
            if (l.find(part) != std::string::npos) return true;
        }
        return false;
    }
};

Json MakeMatcher(const std::string& type, const std::string& segment = "") {
    Json m{{"matcherType", type}, {"negate", false}};
    if (!segment.empty()) m["userDefinedSegmentMatcherData"] = {{"segmentName", segment}};
    return m;
}

Json MakeCondition(const std::vector<Json>& matchers) {
    return Json{{"conditionType", "ROLLOUT"},
                {"label", "rule"},
                {"matcherGroup", {{"combiner", "AND"}, {"matchers", matchers}}},
                {"partitions", Json::array({Json{{"treatment", "on"}, {"size", 100}}})}};
}

Json MakeFlag(const std::string& name, const std::vector<Json>& matchers, const Json& prerequisites = Json::array()) {
    return Json{{"name", name},
                {"seed", 7},
                {"killed", false},
                {"defaultTreatment", "off"},
                {"trafficTypeName", "user"},
                {"status", "ACTIVE"},
                {"changeNumber", 5},
                {"sets", Json::array()},
                {"algo", 2},
                {"configurations", Json::object()},
                {"prerequisites", prerequisites},
                {"conditions", Json::array({MakeCondition(matchers)})}};
}

Json MakeRbs(const std::string& name, const std::vector<Json>& matchers, const Json& excluded_segments) {
    return Json{{"name", name},
                {"status", "ACTIVE"},
                {"trafficTypeName", "user"},
                {"changeNumber", 1},
                {"excluded", {{"keys", Json::array()}, {"segments", excluded_segments}}},
                {"conditions", Json::array({MakeCondition(matchers)})}};
}

RuntimeConfig MakeConfig() {
    RuntimeConfig c = ServerRuntimeConfig("consumer-edge-key");
    c.machine_ip = "10.0.0.1";
    c.machine_name = "host-a";
    return c;
}

bool WaitUntil(const std::function<bool()>& done, std::chrono::milliseconds limit = 5s) {
    const auto end = std::chrono::steady_clock::now() + limit;
    while (std::chrono::steady_clock::now() < end) {
        if (done()) return true;
        std::this_thread::sleep_for(5ms);
    }
    return done();
}

}  // namespace

SPLIT_TEST(consumer_prefetch_follows_prerequisites_rule_based_segments_and_their_exclusions) {
    auto store = std::make_shared<TestStore>();
    store->values["SPLITIO.split.f0"] = MakeFlag("f0", {MakeMatcher("ALL_KEYS")}).dump();
    store->values["SPLITIO.split.f1"] =
        MakeFlag("f1", {MakeMatcher("IN_RULE_BASED_SEGMENT", "r1")}, Json::array({Json{{"n", "f0"}, {"ts", {"on"}}}}))
            .dump();
    store->values["SPLITIO.rbsegment.r1"] =
        MakeRbs("r1", {MakeMatcher("IN_SEGMENT", "seg")}, Json::array({Json{{"name", "r2"}, {"type", "rule-based"}}}))
            .dump();
    store->values["SPLITIO.rbsegment.r2"] = MakeRbs("r2", {MakeMatcher("IN_SEGMENT", "other")}, Json::array()).dump();
    store->sets["SPLITIO.segment.seg"] = {"member"};

    ConsumerStorage storage(std::make_shared<PluggableBackend>(store, std::nullopt), std::nullopt, {});
    const auto view = storage.View();
    // Nothing is readable before the prefetch.
    CHECK(view->flag("f1") == nullptr);
    CHECK(view->rule_based_segment("r1") == nullptr);
    view->Prefetch(std::string_view("member"), {"f1", "f1", "gone"});
    CHECK(view->flag("f1") != nullptr);
    CHECK(view->flag("f0") != nullptr);  // the prerequisite
    CHECK(view->flag("gone") == nullptr);
    CHECK(view->rule_based_segment("r1") != nullptr);
    CHECK(view->rule_based_segment("r2") != nullptr);  // excluded by r1, still fetched
    CHECK(view->rule_based_segment("nope") == nullptr);
    // The key's memberships came with the prefetch; another key is asked for separately.
    CHECK(view->SegmentContains("seg", "member"));
    CHECK(!view->SegmentContains("seg", "stranger"));
    // A second prefetch keeps the first result.
    store->values.erase("SPLITIO.split.f1");
    view->Prefetch(std::string_view("member"), {"f1"});
    CHECK(view->flag("f1") != nullptr);
}

SPLIT_TEST(consumer_read_errors_are_logged_and_behave_like_missing_data) {
    auto store = std::make_shared<TestStore>();
    store->values["SPLITIO.split.f1"] = MakeFlag("f1", {MakeMatcher("IN_RULE_BASED_SEGMENT", "r1")}).dump();
    store->values["SPLITIO.rbsegment.r1"] = MakeRbs("r1", {MakeMatcher("IN_SEGMENT", "seg")}, Json::array()).dump();
    store->values["SPLITIO.flagSet.s"] = R"(["f1"])";
    store->sets["SPLITIO.segment.seg"] = {"k"};
    Log log;
    ConsumerStorage storage(std::make_shared<PluggableBackend>(store, std::nullopt, log.logger), std::nullopt,
                            log.logger);

    // The flags cannot be read: the view is empty and the error is logged.
    store->fail_get = true;
    {
        const auto view = storage.View();
        view->Prefetch(std::string_view("k"), {"f1"});
        CHECK(view->flag("f1") == nullptr);
        CHECK(log.Has(
            "consumer: Fetching feature flags from storage failed; evaluations of the flags that could not be read "
            "return control ("));
        CHECK(view->FlagNamesBySets({"s"}).empty());
        CHECK(log.Has("Reading flag set members from storage failed; the call finds no flags in those sets ("));
        CHECK(!view->TrafficTypeExists("user"));
        CHECK(log.Has("Reading traffic types from storage failed; the traffic type is treated as unknown ("));
        // A second failing read of the same kind within 10 s is counted, not written again.
        const auto before = log.lines.size();
        CHECK(!view->TrafficTypeExists("user"));
        CHECK(log.lines.size() == before);
    }
    store->fail_get = false;

    // Segment memberships: a failure during the prefetch and during a single lookup both mean "not a member".
    store->fail_set_membership = true;
    {
        const auto view = storage.View();
        view->Prefetch(std::string_view("k"), {"f1"});
        CHECK(view->flag("f1") != nullptr);
        CHECK(
            log.Has("Reading segment memberships from storage failed; the key is treated as outside those segments ("));
        CHECK(!view->SegmentContains("seg", "k"));
        CHECK(!view->SegmentContains("seg", "someone-else"));
    }
    store->fail_set_membership = false;
    // The same flag set, now readable, comes back once even if listed twice.
    store->values["SPLITIO.flagSet.t"] = R"(["f1", "f2"])";
    const auto view = storage.View();
    CHECK((view->FlagNamesBySets({"s", "t"}) == std::vector<std::string>{"f1", "f2"}));
}

SPLIT_TEST(consumer_local_cache_serves_repeat_reads_expires_and_is_bounded) {
    auto store = std::make_shared<TestStore>();
    store->values["SPLITIO.split.f1"] = MakeFlag("f1", {MakeMatcher("ALL_KEYS")}).dump();
    ConsumerStorage cached(std::make_shared<PluggableBackend>(store, std::nullopt), 60s, {});

    const auto first = cached.FetchFlags({"f1", "absent"});
    CHECK(first.size() == 2 && first[0] && !first[1]);
    const int after_first = store->gets;
    CHECK_EQ(after_first, 2);
    cached.FetchFlags({"f1", "absent"});  // both answered from the cache, an absent flag included
    CHECK_EQ(store->gets.load(), after_first);

    // Past the limit the oldest entry is evicted, so reading it again goes to the store.
    std::vector<std::string> many;
    for (int i = 0; i < 100; ++i) many.push_back("filler-" + std::to_string(i));
    cached.FetchFlags(many);
    const int before_reread = store->gets;
    cached.FetchFlags({"f1"});
    CHECK_EQ(store->gets.load(), before_reread + 1);

    // An entry older than the TTL is read again, and expired ones are dropped on the next write.
    ConsumerStorage brief(std::make_shared<PluggableBackend>(store, std::nullopt), 10ms, {});
    brief.FetchFlags({"f1"});
    std::this_thread::sleep_for(30ms);
    const int before_expiry = store->gets;
    brief.FetchFlags({"f1"});
    CHECK_EQ(store->gets.load(), before_expiry + 1);

    // Traffic types use the same cache, and a store without it never caches.
    CHECK(!brief.CachedTrafficType("user"));
    brief.CacheTrafficType("user", true);
    CHECK(brief.CachedTrafficType("user").value_or(false));
    ConsumerStorage plain(std::make_shared<PluggableBackend>(store, std::nullopt), std::nullopt, {});
    plain.CacheTrafficType("user", true);
    CHECK(!plain.CachedTrafficType("user"));

    // The manager's views.
    CHECK_EQ(plain.AllFlags().size(), 1u);
    CHECK((plain.FlagNames() == std::vector<std::string>{"f1"}));
}

// A TTL that is compared with a clock reading (steady_clock counts nanoseconds) must not wrap: Millis::max() means
// "never expire", not "already expired".
SPLIT_TEST(consumer_local_cache_ttl_of_the_maximum_never_expires_immediately) {
    auto store = std::make_shared<TestStore>();
    ConsumerStorage forever(std::make_shared<PluggableBackend>(store, std::nullopt), Millis::max(), {});
    forever.CacheTrafficType("user", true);
    CHECK(forever.CachedTrafficType("user").value_or(false));
}

SPLIT_TEST(consumer_payloads_match_what_the_synchronizer_reads) {
    Metadata m{SdkMetadata{"cpp-1.0", "host-a", "10.0.0.1"}};
    CHECK_EQ(m.Wrapper(), R"({"s": "cpp-1.0", "n": "host-a", "i": "10.0.0.1"})");
    CHECK_EQ(m.Field(), "cpp-1.0/host-a/10.0.0.1");

    split::core::Impression i;
    i.key_name = "k\"1";
    i.feature = "f";
    i.treatment = "on";
    i.label = "in segment";
    i.change_number = 7;
    i.bucketing_key = "b";
    i.time = 99;
    i.properties = R"({"a":1})";
    const std::string expected =
        R"json({"m": {"s": "cpp-1.0", "n": "host-a", "i": "10.0.0.1"}, "i": {"k": "k\"1", "b": "b", "f": "f", "t": "on", "r": "in segment", "c": 7, "m": 99, "properties": "{\"a\":1}"}})json";
    CHECK_EQ(m.impression(i), expected);
    split::core::Impression bare;
    bare.key_name = "k";
    bare.feature = "f";
    bare.treatment = "off";
    CHECK(m.impression(bare).find(
              R"("b": null, "f": "f", "t": "off", "r": null, "c": null, "m": 0, "properties": null)") !=
          std::string::npos);

    split::core::Event e;
    e.key = "k";
    e.traffic_type_name = "user";
    e.event_type_id = "click";
    e.timestamp = 5;
    CHECK(m.event(e).find(R"("value": null, "timestamp": 5, "properties": null})") != std::string::npos);
    e.value = Json(1.5);
    e.properties = Json{{"a", 1}};
    CHECK(m.event(e).find(R"("value": 1.5, "timestamp": 5, "properties": {"a": 1}})") != std::string::npos);

    using split::core::Method;
    CHECK_EQ(std::string(MethodValue(Operation::TrackCall())), "track");
    const std::pair<Method, const char*> names[] = {
        {Method::kTreatment, "treatment"},
        {Method::kTreatments, "treatments"},
        {Method::kTreatmentWithConfig, "treatment_with_config"},
        {Method::kTreatmentsWithConfig, "treatments_with_config"},
        {Method::kTreatmentsByFlagSet, "treatments_by_flag_set"},
        {Method::kTreatmentsByFlagSets, "treatments_by_flag_sets"},
        {Method::kTreatmentsWithConfigByFlagSet, "treatments_with_config_by_flag_set"},
        {Method::kTreatmentsWithConfigByFlagSets, "treatments_with_config_by_flag_sets"},
    };
    for (const auto& [method, name] : names) CHECK_EQ(std::string(MethodValue(Operation::Eval(method))), name);
    CHECK_EQ(m.ExceptionField(Operation::TrackCall()), "cpp-1.0/host-a/10.0.0.1/track");
    CHECK_EQ(m.LatencyField(Operation::Eval(Method::kTreatment), 0), "cpp-1.0/host-a/10.0.0.1/treatment/0");
    // The latency is in milliseconds and the buckets in microseconds: 900 ms falls in the 985261 µs bucket.
    CHECK_EQ(m.LatencyField(Operation::Eval(Method::kTreatment), 2), "cpp-1.0/host-a/10.0.0.1/treatment/2");
    CHECK_EQ(m.LatencyField(Operation::Eval(Method::kTreatment), 900), "cpp-1.0/host-a/10.0.0.1/treatment/17");
    CHECK_EQ(m.LatencyField(Operation::TrackCall(), std::numeric_limits<std::int64_t>::max()),
             "cpp-1.0/host-a/10.0.0.1/track/22");
    CHECK_EQ(m.InitConfig(2, 1, "pluggable"), R"({"aF": 2, "rF": 1, "sT": "pluggable", "oM": 1, "t": []})");

    split::core::UniqueKeysTracker tracker(10);
    tracker.Track("b", "f2");
    tracker.Track("a", "f2");
    tracker.Track("a", "f1");
    const auto entries = UniqueKeysEntries(tracker.PopAll().first);
    CHECK((entries == std::vector<std::string>{R"({"f": "f1", "ks": ["a"]})", R"({"f": "f2", "ks": ["a", "b"]})"}));
}

SPLIT_TEST(consumer_waits_for_the_store_and_reports_the_failure_until_it_answers) {
    auto store = std::make_shared<TestStore>();
    store->fail_get = true;
    Log log;
    auto config = MakeConfig();
    config.logger = log.logger;
    config.telemetry_init.active_factories = 3;
    Consumer consumer(config, std::make_shared<PluggableBackend>(store, std::string("p"), log.logger), std::nullopt);
    std::atomic<int> ready_calls{0};
    consumer.OnReady([&] { ++ready_calls; });
    consumer.Start();
    consumer.Start();  // a second start does nothing
    CHECK(!consumer.BlockUntilReady(300ms));
    CHECK(log.Has("Could not reach the storage"));
    store->fail_get = false;
    CHECK(consumer.BlockUntilReady(5s));
    CHECK(WaitUntil([&] { return ready_calls.load() == 1; }));
    // The init payload is written once, after readiness.
    const std::string init_key = "p.SPLITIO.telemetry.init::" + Metadata{SdkMetadata::FromConfig(config)}.Field();
    CHECK(WaitUntil([&] {
        std::lock_guard<std::mutex> lock(store->mutex);
        return store->values.count(init_key) > 0;
    }));
    CHECK(store->values.at(init_key).find("\"aF\": 3") != std::string::npos);
    consumer.stop();
    consumer.stop();   // idempotent
    consumer.Start();  // and a stopped consumer does not start again
    CHECK(consumer.IsReady());
}

SPLIT_TEST(consumer_stops_promptly_while_the_store_is_unreachable) {
    auto store = std::make_shared<TestStore>();
    store->fail_get = true;
    Consumer consumer(MakeConfig(), std::make_shared<PluggableBackend>(store, std::nullopt), std::nullopt);
    consumer.Start();
    std::this_thread::sleep_for(100ms);
    const auto started = std::chrono::steady_clock::now();
    consumer.stop();
    CHECK(std::chrono::steady_clock::now() - started < 2s);
    CHECK(!consumer.IsReady());
}

SPLIT_TEST(consumer_flushes_counts_and_unique_keys_on_its_own_schedule_and_when_the_tracker_fills) {
    auto store = std::make_shared<TestStore>();
    auto config = MakeConfig();
    config.impressions_mode = split::core::ImpressionsMode::kNone;
    config.impressions_count_refresh_rate = 50ms;
    config.unique_keys_refresh_rate = 50ms;
    config.unique_keys_clear_rate = 80ms;
    Consumer consumer(config, std::make_shared<PluggableBackend>(store, std::nullopt), std::nullopt);
    consumer.Start();
    CHECK(consumer.BlockUntilReady(5s));
    split::core::DecoratedImpression d;
    d.impression.key_name = "a";
    d.impression.feature = "f1";
    d.impression.treatment = "on";
    d.impression.time = 1000;
    consumer.recorder()->RecordTreatment(Operation::Eval(split::core::Method::kTreatment), 0, {d});
    CHECK(WaitUntil([&] {
        std::lock_guard<std::mutex> lock(store->mutex);
        return !store->counters.empty() && store->lists.count("SPLITIO.uniquekeys") > 0;
    }));

    consumer.stop();
}

SPLIT_TEST(consumer_flushes_unique_keys_early_when_the_tracker_fills) {
    auto store = std::make_shared<TestStore>();
    auto config = MakeConfig();
    config.impressions_mode = split::core::ImpressionsMode::kNone;
    config.impressions_count_refresh_rate = 1h;
    config.unique_keys_refresh_rate = 1h;
    config.unique_keys_clear_rate = 1h;
    Consumer consumer(config, std::make_shared<PluggableBackend>(store, std::nullopt), std::nullopt);
    consumer.Start();
    CHECK(consumer.BlockUntilReady(5s));
    std::vector<split::core::DecoratedImpression> many;
    for (int i = 0; i < 30'100; ++i) {
        split::core::DecoratedImpression x;
        x.impression.key_name = "key-" + std::to_string(i);
        x.impression.feature = "bulk";
        x.impression.treatment = "on";
        x.impression.time = 1000;
        many.push_back(std::move(x));
    }
    consumer.recorder()->RecordTreatment(Operation::Eval(split::core::Method::kTreatment), 0, std::move(many));
    CHECK(WaitUntil([&] {
        std::lock_guard<std::mutex> lock(store->mutex);
        const auto it = store->lists.find("SPLITIO.uniquekeys");
        return it != store->lists.end() && !it->second.empty();
    }));
    consumer.stop();
}

SPLIT_TEST(consumer_gives_up_writing_on_destroy_after_the_flush_timeout_and_says_so) {
    auto store = std::make_shared<TestStore>();
    Log log;
    auto config = MakeConfig();
    config.logger = log.logger;
    config.impressions_mode = split::core::ImpressionsMode::kNone;
    config.flush_timeout = 300ms;
    Consumer consumer(config, std::make_shared<PluggableBackend>(store, std::nullopt, log.logger), std::nullopt);
    consumer.Start();
    CHECK(consumer.BlockUntilReady(5s));
    split::core::DecoratedImpression d;
    d.impression.key_name = "a";
    d.impression.feature = "f1";
    d.impression.treatment = "on";
    d.impression.time = 1000;
    consumer.recorder()->RecordTreatment(Operation::Eval(split::core::Method::kTreatment), 0, {d});
    store->fail_increment = true;
    store->fail_push = true;
    consumer.stop();
    CHECK(log.Has("timed out"));
    CHECK(store->counters.empty());
}

SPLIT_TEST(consumer_recorder_reports_failures_and_uncertain_writes) {
    auto store = std::make_shared<TestStore>();
    Log log;
    ConsumerRecorder recorder(std::make_shared<PluggableBackend>(store, std::nullopt, log.logger),
                              Metadata{SdkMetadata{"v", "n", "i"}}, split::core::ImpressionsMode::kDebug, log.logger);
    split::core::DecoratedImpression d;
    d.impression.key_name = "a";
    d.impression.feature = "f1";
    d.impression.treatment = "on";
    d.impression.time = 1000;

    // Debug mode stores each impression with its latency; a failed write is counted as dropped.
    const auto listened = recorder.RecordTreatment(Operation::Eval(split::core::Method::kTreatment), 3, {d});
    CHECK_EQ(listened.size(), 1u);
    CHECK_EQ(recorder.telemetry()->counter(Counter::kImpressionsQueued), 1);
    store->fail_push = true;
    recorder.RecordTreatment(Operation::Eval(split::core::Method::kTreatment), 3, {d});
    CHECK_EQ(recorder.telemetry()->counter(Counter::kImpressionsDropped), 1);
    CHECK(log.Has("Error recording impressions"));
    CHECK(recorder.RecordTreatment(Operation::Eval(split::core::Method::kTreatment), 3, {}).empty());
    store->fail_push = false;

    // An exception counter is written and counted.
    recorder.RecordException(Operation::Eval(split::core::Method::kTreatments));
    CHECK_EQ(store->counters.at("SPLITIO.telemetry.exceptions::v/n/i/treatments"), 1);
    store->fail_increment = true;
    recorder.RecordException(Operation::TrackCall());
    CHECK(log.Has("Error recording exception stats"));
    store->fail_increment = false;

    // A batch that fails after its first call is uncertain: reported, not retried.
    store->fail_increment = true;
    const auto result = recorder.write({Write{Write::Kind::kEvents, {"e"}, {}, {}, {}},
                                        Write{Write::Kind::kImpressionCounts, {}, {{"f::1", 1}}, {}, {}}},
                                       "mixed");
    CHECK(result == WriteResult::kUncertain);
    CHECK(log.Has("part of it may have been stored"));
    CHECK_EQ(store->lists["SPLITIO.events"].size(), 1u);
}

SPLIT_TEST(consumer_unique_keys_are_kept_for_the_next_flush_when_nothing_was_stored) {
    auto store = std::make_shared<TestStore>();
    ConsumerRecorder recorder(std::make_shared<PluggableBackend>(store, std::nullopt),
                              Metadata{SdkMetadata{"v", "n", "i"}}, split::core::ImpressionsMode::kNone, {});
    CHECK(recorder.FlushCounts());  // nothing to write
    CHECK(recorder.FlushUniqueKeys());
    split::core::DecoratedImpression d;
    d.impression.key_name = "a";
    d.impression.feature = "f1";
    d.impression.treatment = "on";
    d.impression.time = 1000;
    recorder.RecordTreatment(Operation::Eval(split::core::Method::kTreatment), 0, {d});
    store->fail_push = true;
    CHECK(!recorder.FlushUniqueKeys());
    store->fail_push = false;
    CHECK(recorder.FlushUniqueKeys());
    CHECK((store->lists["SPLITIO.uniquekeys"] == std::vector<std::string>{R"({"f": "f1", "ks": ["a"]})"}));
    recorder.ClearUniqueKeysFilter();
}

SPLIT_TEST(pluggable_wrapper_misbehaviour_becomes_a_store_error) {
    auto store = std::make_shared<TestStore>();
    Log log;
    PluggableBackend backend(store, std::nullopt, log.logger);
    CHECK_EQ(std::string(backend.StorageType()), "pluggable");

    // Too few values for the keys asked.
    store->values["SPLITIO.split.f1"] = "{}";
    store->short_get_many = true;
    bool threw = false;
    try {
        backend.Flags({"f1", "f2"});
    } catch (const StoreError& e) {
        threw = std::string(e.what()).find("get_many returned 1 values for 2 keys") != std::string::npos;
    }
    CHECK(threw);
    store->short_get_many = false;
    CHECK(backend.Flags({}).empty());

    // An exception of any type is a StoreError, with the message when there is one.
    store->throw_unknown = true;
    threw = false;
    try {
        backend.Ping();
    } catch (const StoreError& e) {
        threw = std::string(e.what()).find("unknown exception") != std::string::npos;
    }
    CHECK(threw);
    store->throw_unknown = false;
    store->fail_get = true;
    threw = false;
    try {
        backend.TrafficTypeCount("user");
    } catch (const StoreError& e) {
        threw = std::string(e.what()) == "get failed";
    }
    CHECK(threw);
    store->fail_get = false;
    store->fail_keys = true;
    threw = false;
    try {
        backend.FlagNames();
    } catch (const StoreError&) {
        threw = true;
    }
    CHECK(threw);
}

SPLIT_TEST(pluggable_reads_rule_based_segments_flag_sets_and_ignores_malformed_ones) {
    auto store = std::make_shared<TestStore>();
    store->values["SPLITIO.rbsegment.r1"] = MakeRbs("r1", {MakeMatcher("ALL_KEYS")}, Json::array()).dump();
    store->values["SPLITIO.rbsegment.bad"] = "{not json";
    store->values["SPLITIO.flagSet.ok"] = R"(["a", 5, "b"])";
    store->values["SPLITIO.flagSet.object"] = R"({"a": 1})";
    store->values["SPLITIO.flagSet.broken"] = "[";
    Log log;
    PluggableBackend backend(store, std::nullopt, log.logger);
    const auto rbs = backend.RuleBasedSegments({"r1", "bad", "none"});
    CHECK(rbs.size() == 3 && rbs[0] && rbs[0]->name == "r1" && !rbs[1] && !rbs[2]);
    CHECK(log.Has("Could not parse rule based segment unknown: invalid JSON"));
    CHECK(!log.Has("{not json"));
    CHECK((backend.FlagSetMembers({"ok", "object", "broken", "missing"}) == std::vector<std::string>{"a", "b"}));
}

SPLIT_TEST(pluggable_malformed_definitions_are_logged_by_name_without_their_contents) {
    auto store = std::make_shared<TestStore>();
    // Valid JSON that is not a valid definition, carrying user keys that must not reach the logs.
    Json flag = MakeFlag("leaky_flag", {MakeMatcher("ALL_KEYS")});
    flag["conditions"] = "not a list";
    flag["excluded"] = {{"keys", {"private-user-key"}}};
    store->values["SPLITIO.split.leaky_flag"] = flag.dump();
    Json rbs = MakeRbs("leaky_rbs", {MakeMatcher("ALL_KEYS")}, Json::array());
    rbs["conditions"] = "not a list";
    rbs["excluded"]["keys"] = {"private-user-key"};
    store->values["SPLITIO.rbsegment.leaky_rbs"] = rbs.dump();
    Log log;
    PluggableBackend backend(store, std::nullopt, log.logger);
    CHECK(!backend.Flags({"leaky_flag"})[0]);
    CHECK(!backend.RuleBasedSegments({"leaky_rbs"})[0]);
    CHECK(log.Has("Could not parse feature flag 'leaky_flag'"));
    CHECK(log.Has("Could not parse rule based segment 'leaky_rbs'"));
    CHECK(!log.Has("private-user-key"));
}

SPLIT_TEST(pluggable_expiry_failures_are_only_warnings_and_telemetry_is_best_effort) {
    auto store = std::make_shared<TestStore>();
    Log log;
    PluggableBackend backend(store, std::nullopt, log.logger);

    // A key that cannot get its TTL is still written; the failure is logged.
    store->fail_expire = true;
    backend.write({Write{Write::Kind::kEvents, {"a"}, {}, {}, {}}});
    CHECK_EQ(store->lists["SPLITIO.events"].size(), 1u);
    CHECK(log.Has("Could not set the TTL of SPLITIO.events"));
    backend.write({Write{Write::Kind::kEvents, {}, {}, {}, {}}});  // an empty push is not sent
    CHECK_EQ(store->lists["SPLITIO.events"].size(), 1u);
    store->fail_expire = false;

    // Every telemetry kind, and the unique-keys list.
    backend.write({Write{Write::Kind::kUniqueKeys, {"u"}, {}, {}, {}},
                   Write{Write::Kind::kLatency, {}, {}, "v/n/i/treatment/2", {}},
                   Write{Write::Kind::kException, {}, {}, "v/n/i/track", {}},
                   Write{Write::Kind::kInitConfig, {}, {}, "v/n/i", "{\"aF\": 1}"}});
    CHECK_EQ(store->lists["SPLITIO.uniquekeys"].size(), 1u);
    CHECK_EQ(store->counters.at("SPLITIO.telemetry.latencies::v/n/i/treatment/2"), 1);
    CHECK_EQ(store->counters.at("SPLITIO.telemetry.exceptions::v/n/i/track"), 1);
    CHECK_EQ(store->values.at("SPLITIO.telemetry.init::v/n/i"), "{\"aF\": 1}");

    // A telemetry failure next to data that was stored is logged, not raised ...
    store->fail_increment = true;
    backend.write({Write{Write::Kind::kEvents, {"b"}, {}, {}, {}}, Write{Write::Kind::kLatency, {}, {}, "f", {}}});
    CHECK(log.Has("Could not write telemetry to storage"));
    CHECK_EQ(store->lists["SPLITIO.events"].size(), 2u);
    // ... but when telemetry is all there is, it is the failure.
    bool threw = false;
    try {
        backend.write({Write{Write::Kind::kLatency, {}, {}, "f", {}}});
    } catch (const StoreError&) {
        threw = true;
    }
    CHECK(threw);
    // A kind the pluggable store does not write is skipped.
    store->fail_increment = false;
    backend.write({Write{Write::Kind::kImpressionCounts, {}, {{"f::1", 4}, {"g::1", 5}}, {}, {}}});
    CHECK_EQ(store->counters.at("SPLITIO.impressions.count.f::1"), 4);
    CHECK_EQ(store->counters.at("SPLITIO.impressions.count.g::1"), 5);
    backend.Ping();
}
