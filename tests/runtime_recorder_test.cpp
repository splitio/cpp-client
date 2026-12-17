#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "check.hpp"
#include "client_side/flavor.hpp"
#include "runtime/delivery.hpp"
#include "runtime/flavor.hpp"
#include "runtime/recorder.hpp"
#include "runtime/senders.hpp"
#include "runtime/telemetry.hpp"
#include "server_config.hpp"

using namespace split::runtime;
using split::core::DecoratedImpression;
using split::core::Event;
using split::core::Impression;
using split::core::ImpressionsMode;
using split::core::Json;
using split::core::Method;

namespace {

DecoratedImpression Decorated(const std::string& feature, const std::string& key, bool disabled) {
    Impression i;
    i.key_name = key;
    i.feature = feature;
    i.treatment = "on";
    i.change_number = 1;
    i.time = NowMs();
    return DecoratedImpression{i, disabled};
}

Event MakeEvent(std::size_t size) {
    Event e;
    e.key = "k";
    e.traffic_type_name = "user";
    e.event_type_id = "e";
    e.timestamp = 1;
    e.size = size;
    return e;
}

Impression Imp(const std::string& feature, const std::string& key, const char* properties) {
    Impression i;
    i.key_name = key;
    i.feature = feature;
    i.treatment = "on";
    i.label = "default rule";
    i.change_number = 3;
    i.time = 10;
    if (properties != nullptr) i.properties = properties;
    return i;
}

}  // namespace

SPLIT_TEST(recorder_optimized_mode_dedupes_counts_and_tracks_disabled_flags) {
    RuntimeConfig config = ServerRuntimeConfig("key");
    auto t = std::make_shared<TelemetryStorage>();
    Recorder recorder(config, t);
    const auto op = Operation::Eval(Method::kTreatment);
    CHECK_EQ(recorder.RecordTreatment(op, 1, {Decorated("f", "k", false)}).size(), static_cast<std::size_t>(1));
    recorder.RecordTreatment(op, 1, {Decorated("f", "k", false)});
    recorder.RecordTreatment(op, 1, {Decorated("g", "k", true)});
    CHECK_EQ(recorder.QueuedImpressions(), static_cast<std::size_t>(1));
    CHECK_EQ(t->counter(Counter::kImpressionsQueued), static_cast<std::int64_t>(1));
    CHECK_EQ(t->counter(Counter::kImpressionsDeduped), static_cast<std::int64_t>(2));
    CHECK_EQ(recorder.PopCounts().size(), static_cast<std::size_t>(2));
    auto keys = recorder.PopUniqueKeys();
    CHECK(keys.count("g") == 1 && keys["g"].size() == 1);
}

// Declining consent discards the unique keys waiting to be sent. The "already seen" memory of those pairs goes with
// them: a pair recorded after a later grant is new data again and is reported (the JS and Dart SDKs, whose trackers
// hold no memory beyond what is waiting, report it too). The impressions observer keeps its memory, as in both SDKs.
SPLIT_TEST(recorder_declined_consent_forgets_the_unique_keys_it_discarded) {
    RuntimeConfig config = ServerRuntimeConfig("key");
    auto t = std::make_shared<TelemetryStorage>();
    Recorder recorder(config, t);
    const auto op = Operation::Eval(Method::kTreatment);
    recorder.RecordTreatment(op, 1, {Decorated("g", "k", true)});  // a disabled flag reports unique keys
    recorder.set_consent(Consent::kDeclined);                      // the pair waiting to be sent is discarded
    CHECK(recorder.PopUniqueKeys().empty());
    recorder.set_consent(Consent::kGranted);
    recorder.RecordTreatment(op, 1, {Decorated("g", "k", true)});  // the same pair, after the grant
    auto keys = recorder.PopUniqueKeys();
    CHECK(keys.count("g") == 1 && keys["g"].count("k") == 1);
}

// Recording that races a decline either lands before the discard or is refused: once set_consent(kDeclined) has
// returned and the recording threads have stopped, nothing recorded is left. The window is small, so the race is
// repeated; without the check under each queue's lock this leaves data behind within a few iterations.
SPLIT_TEST(recorder_recording_racing_a_decline_leaves_nothing_queued) {
    for (int round = 0; round < 200; ++round) {
        RuntimeConfig config = ServerRuntimeConfig("key");
        config.impressions_mode = ImpressionsMode::kDebug;
        auto t = std::make_shared<TelemetryStorage>();
        Recorder recorder(config, t);
        std::atomic<bool> go{false};
        std::atomic<bool> declined{false};
        std::vector<std::thread> threads;
        for (int i = 0; i < 4; ++i) {
            threads.emplace_back([&, i] {
                while (!go.load()) std::this_thread::yield();
                const auto op = Operation::Eval(Method::kTreatment);
                // Record until the decline is visible, then a few more calls that must all be refused.
                for (int n = 0; n < 50 || !declined.load(); ++n) {
                    recorder.RecordEvent(MakeEvent(10), 1);
                    recorder.RecordTreatment(op, 1,
                                             {Decorated("f" + std::to_string(i), "k" + std::to_string(n), n % 2)});
                    if (n > 100000) break;
                }
                CHECK(!recorder.RecordEvent(MakeEvent(10), 1));
                CHECK(recorder.RecordTreatment(op, 1, {Decorated("f", "late", false)}).empty());
            });
        }
        go.store(true);
        recorder.set_consent(Consent::kDeclined);
        declined.store(true);
        for (auto& th : threads) th.join();
        const auto pending = recorder.Pending();
        CHECK_EQ(pending.first, static_cast<std::size_t>(0));
        CHECK_EQ(pending.second, static_cast<std::size_t>(0));
        CHECK(recorder.PopCounts().empty());
        CHECK(recorder.PopUniqueKeys().empty());
    }
}

// A batch that was in flight when consent was declined is not kept for a retry when its post fails.
SPLIT_TEST(recorder_failed_batches_are_not_requeued_after_a_decline) {
    RuntimeConfig config = ServerRuntimeConfig("key");
    config.impressions_mode = ImpressionsMode::kDebug;
    auto t = std::make_shared<TelemetryStorage>();
    Recorder recorder(config, t);
    recorder.RecordTreatment(Operation::Eval(Method::kTreatment), 1, {Decorated("f", "k", false)});
    recorder.RecordEvent(MakeEvent(10), 1);
    auto impressions = recorder.TakeImpressions(10);
    auto events = recorder.TakeEvents(10);
    CHECK_EQ(impressions.size(), static_cast<std::size_t>(1));
    CHECK_EQ(events.size(), static_cast<std::size_t>(1));
    recorder.set_consent(Consent::kDeclined);
    CHECK_EQ(recorder.RequeueImpressions(std::move(impressions)), static_cast<std::size_t>(0));
    CHECK_EQ(recorder.RequeueEvents(std::move(events)), static_cast<std::size_t>(0));
    const auto pending = recorder.Pending();
    CHECK_EQ(pending.first, static_cast<std::size_t>(0));
    CHECK_EQ(pending.second, static_cast<std::size_t>(0));
}

SPLIT_TEST(recorder_full_queues_drop_count_and_signal) {
    RuntimeConfig config = ServerRuntimeConfig("key");
    config.impressions_mode = ImpressionsMode::kDebug;
    config.impressions_queue_size = 2;
    config.events_queue_size = 2;
    auto t = std::make_shared<TelemetryStorage>();
    Recorder recorder(config, t);
    recorder.RecordTreatment(Operation::Eval(Method::kTreatments), 1,
                             {Decorated("f", "k0", false), Decorated("f", "k1", false), Decorated("f", "k2", false)});
    CHECK_EQ(t->counter(Counter::kImpressionsQueued), static_cast<std::int64_t>(2));
    CHECK_EQ(t->counter(Counter::kImpressionsDropped), static_cast<std::int64_t>(1));
    const unsigned signalled = recorder.signals().WaitUntil(std::chrono::steady_clock::now());
    CHECK((signalled & FlushSignals::kImpressions) != 0);
    CHECK(recorder.RecordEvent(MakeEvent(10), 1));
    CHECK(!recorder.RecordEvent(MakeEvent(kMaxEventsBytes), 1));  // byte limit
    CHECK(recorder.RecordEvent(MakeEvent(10), 1));
    CHECK(!recorder.RecordEvent(MakeEvent(10), 1));  // count limit
    CHECK_EQ(t->counter(Counter::kEventsQueued), static_cast<std::int64_t>(2));
    CHECK_EQ(t->counter(Counter::kEventsDropped), static_cast<std::int64_t>(2));
    CHECK_EQ(recorder.PopEvents(5).size(), static_cast<std::size_t>(2));
    CHECK(recorder.RecordEvent(MakeEvent(10), 1));  // popping frees room
}

SPLIT_TEST(recorder_failed_bulks_come_back_first_and_are_bounded) {
    RuntimeConfig config = ServerRuntimeConfig("key");
    config.impressions_mode = ImpressionsMode::kDebug;
    config.impressions_queue_size = 3;
    Recorder recorder(config, std::make_shared<TelemetryStorage>());
    recorder.RecordTreatment(Operation::Eval(Method::kTreatment), 1, {Decorated("f", "new", false)});
    std::vector<Impression> failed;
    for (int i = 0; i < 4; ++i) failed.push_back(Imp("f", "old" + std::to_string(i), nullptr));
    CHECK_EQ(recorder.RequeueImpressions(failed), static_cast<std::size_t>(1));
    const auto batch = recorder.TakeImpressions(10);
    CHECK_EQ(batch.size(), static_cast<std::size_t>(4));
    CHECK(batch.front().key_name == "old0" && batch.back().key_name == "new");
    CHECK(recorder.Pending() == std::make_pair(std::size_t{0}, std::size_t{0}));
}

SPLIT_TEST(senders_impressions_grouped_by_sorted_feature) {
    const Json bulk = ImpressionsBulk({Imp("b", "k1", nullptr), Imp("a", "k2", "{\"x\":1}"), Imp("b", "k3", nullptr)});
    const auto row = [](const char* k) {
        return Json{{"k", k}, {"t", "on"}, {"m", 10}, {"c", 3}, {"r", "default rule"}, {"b", nullptr}, {"pt", nullptr}};
    };
    Json a = row("k2");
    a["properties"] = "{\"x\":1}";
    CHECK(bulk == Json::array({Json{{"f", "a"}, {"i", Json::array({a})}},
                               Json{{"f", "b"}, {"i", Json::array({row("k1"), row("k3")})}}}));
}

SPLIT_TEST(senders_impression_without_a_change_number_leaves_out_c) {
    Impression imp = Imp("f", "k1", nullptr);
    imp.change_number.reset();
    const Json bulk = ImpressionsBulk({imp});
    const Json& row = bulk[0]["i"][0];
    CHECK(!row.contains("c"));
    CHECK_EQ(row["k"].get<std::string>(), std::string("k1"));
}

SPLIT_TEST(senders_counters_and_events_format) {
    CHECK(CountersBulk({{"f", 3'600'000, 2}}) == Json::parse(R"({"pf":[{"f":"f","m":3600000,"rc":2}]})"));
    Event e = MakeEvent(1024);
    e.event_type_id = "click";
    e.timestamp = 5;
    CHECK(EventsBulk({e}) == Json::parse(R"([{"key":"k","trafficTypeName":"user","eventTypeId":"click",
        "value":null,"timestamp":5,"properties":null}])"));
}

SPLIT_TEST(senders_unique_keys_split_into_bulks) {
    split::core::UniqueKeysTracker::Keys cache{{"a", {"1", "2"}}, {"b", {"3", "4", "5"}}};
    CHECK(UniqueKeysBulks(cache, 10) ==
          std::vector<Json>{Json::parse(R"({"keys":[{"f":"a","ks":["1","2"]},{"f":"b","ks":["3","4","5"]}]})")});
    CHECK(UniqueKeysBulks(cache, 2) == (std::vector<Json>{Json::parse(R"({"keys":[{"f":"a","ks":["1","2"]}]})"),
                                                          Json::parse(R"({"keys":[{"f":"b","ks":["3","4"]}]})"),
                                                          Json::parse(R"({"keys":[{"f":"b","ks":["5"]}]})")}));
    CHECK(UniqueKeysBulks({}, 2).empty());
    // After a full bulk the next features share a new one instead of going out one per post.
    split::core::UniqueKeysTracker::Keys many{{"a", {"1"}}, {"b", {"2", "3"}}, {"c", {"4"}}, {"d", {"5"}}};
    CHECK(UniqueKeysBulks(many, 3) ==
          (std::vector<Json>{Json::parse(R"({"keys":[{"f":"a","ks":["1"]},{"f":"b","ks":["2","3"]}]})"),
                             Json::parse(R"({"keys":[{"f":"c","ks":["4"]},{"f":"d","ks":["5"]}]})")}));
    // A feature too large on its own is split; the features around it are still packed.
    split::core::UniqueKeysTracker::Keys large{{"a", {"1"}}, {"b", {"2", "3", "4", "5"}}, {"c", {"6"}}, {"d", {"7"}}};
    CHECK(UniqueKeysBulks(large, 3) ==
          (std::vector<Json>{Json::parse(R"({"keys":[{"f":"a","ks":["1"]}]})"),
                             Json::parse(R"({"keys":[{"f":"b","ks":["2","3","4"]}]})"),
                             Json::parse(R"({"keys":[{"f":"b","ks":["5"]}]})"),
                             Json::parse(R"({"keys":[{"f":"c","ks":["6"]},{"f":"d","ks":["7"]}]})")}));
}

SPLIT_TEST(recorder_device_mode_records_only_the_device_key) {
    RuntimeConfig config = ServerRuntimeConfig("key");
    config.flavor = split::runtime::MakeClientSideFlavor("dev");
    config.impressions_mode = ImpressionsMode::kDebug;
    auto t = std::make_shared<TelemetryStorage>();
    Recorder recorder(config, t);
    const auto listened = recorder.RecordTreatment(
        Operation::Eval(Method::kTreatments), 1,
        {Decorated("f", "dev", false), Decorated("f", "other", false), Decorated("g", "other", true)});
    CHECK_EQ(listened.size(), static_cast<std::size_t>(1));
    CHECK_EQ(recorder.QueuedImpressions(), static_cast<std::size_t>(1));
    CHECK(recorder.PopUniqueKeys().empty());
    Event foreign = MakeEvent(10);
    CHECK(!recorder.RecordEvent(foreign, 1));
    foreign.key = "dev";
    CHECK(recorder.RecordEvent(foreign, 1));
    CHECK_EQ(recorder.QueuedEvents(), static_cast<std::size_t>(1));
    CHECK_EQ(t->counter(Counter::kEventsDropped), static_cast<std::int64_t>(0));
}

SPLIT_TEST(recorder_device_mode_bounds_failed_events_by_bytes) {
    RuntimeConfig config = ServerRuntimeConfig("key");
    config.flavor = split::runtime::MakeClientSideFlavor("k");
    Recorder recorder(config, std::make_shared<TelemetryStorage>());
    const std::size_t half = kMaxEventsBytes / 2;
    CHECK_EQ(recorder.RequeueEvents({MakeEvent(half - 1), MakeEvent(half - 1), MakeEvent(half), MakeEvent(1)}),
             static_cast<std::size_t>(2));
    CHECK_EQ(recorder.TakeEvents(10).size(), static_cast<std::size_t>(2));
    CHECK_EQ(recorder.RequeueEvents({MakeEvent(half - 1), MakeEvent(half - 1)}), static_cast<std::size_t>(0));

    RuntimeConfig server = ServerRuntimeConfig("key");
    Recorder unbounded(server, std::make_shared<TelemetryStorage>());
    CHECK_EQ(unbounded.RequeueEvents({MakeEvent(half - 1), MakeEvent(half - 1), MakeEvent(half), MakeEvent(1)}),
             static_cast<std::size_t>(0));
}

SPLIT_TEST(recorder_device_mode_caps_restored_counts_and_unique_keys) {
    RuntimeConfig config = ServerRuntimeConfig("key");
    config.flavor = split::runtime::MakeClientSideFlavor("dev");
    Recorder recorder(config, std::make_shared<TelemetryStorage>());
    std::vector<split::core::CountPerFeature> counts;
    const std::size_t kDeviceCountsLimit = config.flavor->recording_limits().restored_counts_limit;
    for (std::size_t i = 0; i < kDeviceCountsLimit + 5; ++i) counts.push_back({"f" + std::to_string(i), 0, 1});
    recorder.RestoreCounts(counts);
    recorder.RestoreCounts({{"f0", 0, 4}});
    auto popped = recorder.PopCounts();
    CHECK_EQ(popped.size(), kDeviceCountsLimit);
    for (const auto& c : popped) {
        if (c.feature == "f0") CHECK_EQ(c.count, static_cast<std::int64_t>(5));
    }

    Json fs = Json::array();
    for (std::size_t i = 0; i < split::core::kUniqueKeysCacheSize + 3; ++i) fs.push_back("f" + std::to_string(i));
    recorder.RestoreUniqueKeys(Json{{"keys", Json::array({Json{{"k", "dev"}, {"fs", fs}}})}});
    std::size_t restored = 0;
    for (const auto& [feature, keys] : recorder.PopUniqueKeys()) {
        CHECK(keys.size() == 1 && keys.count("dev") == 1);
        restored += keys.size();
    }
    CHECK_EQ(restored, split::core::kUniqueKeysCacheSize);
}

SPLIT_TEST(recorder_device_mode_dedupe_cache_is_bounded) {
    split::core::ImpressionsManager manager(ImpressionsMode::kOptimized, 2);
    const std::int64_t now = 10 * split::core::kHourMs;
    auto at = [&](const std::string& feature) {
        Impression i = Imp(feature, "dev", nullptr);
        i.time = now;
        return std::vector<std::pair<Impression, bool>>{{i, false}};
    };
    CHECK_EQ(manager.Process(at("a"), now).first.to_log.size(), static_cast<std::size_t>(1));
    CHECK_EQ(manager.Process(at("a"), now).first.to_log.size(), static_cast<std::size_t>(0));
    manager.Process(at("b"), now);
    manager.Process(at("c"), now);  // evicts "a"
    CHECK_EQ(manager.Process(at("a"), now).first.to_log.size(), static_cast<std::size_t>(1));
    CHECK_EQ(split::core::kDeviceObserverCacheSize, static_cast<std::size_t>(500));
}

SPLIT_TEST(delivery_unique_keys_cs_bulks_group_features_by_key) {
    split::core::UniqueKeysTracker::Keys cache{{"b", {"dev"}}, {"a", {"dev"}}, {"c", {"dev"}}};
    CHECK(UniqueKeysCsBulks(cache, 10) ==
          std::vector<Json>{Json::parse(R"({"keys":[{"k":"dev","fs":["a","b","c"]}]})")});
    CHECK(UniqueKeysCsBulks(cache, 2) == (std::vector<Json>{Json::parse(R"({"keys":[{"k":"dev","fs":["a","b"]}]})"),
                                                            Json::parse(R"({"keys":[{"k":"dev","fs":["c"]}]})")}));
    CHECK(UniqueKeysCsBulks({}, 2).empty());
}
