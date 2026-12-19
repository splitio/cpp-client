#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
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
#include "split/server_side.hpp"
#include "split/version.hpp"
#include "watchdog.hpp"

using namespace std::chrono_literals;
using namespace split::runtime;
using split::core::Json;

namespace {

// In-memory wrapper; after succeed_writes more push/increment calls, the next fail_writes ones
// throw. The next fail_reads get calls throw.
struct Memory : split::StorageWrapper {
    std::mutex mutex;
    std::map<std::string, std::string> values;
    std::map<std::string, std::vector<std::string>> lists;
    std::map<std::string, std::set<std::string>> sets;
    std::map<std::string, std::int64_t> counters;
    std::map<std::string, std::int64_t> ttls;
    std::atomic<int> succeed_writes{0};
    std::atomic<int> fail_writes{0};
    std::atomic<int> fail_reads{0};

    void Fail() {
        if (succeed_writes.load() > 0) {
            --succeed_writes;
            return;
        }
        if (fail_writes.load() > 0) {
            --fail_writes;
            throw std::runtime_error("injected failure");
        }
    }
    std::optional<std::string> Get(const std::string& key) override {
        if (fail_reads.load() > 0) {
            --fail_reads;
            throw std::runtime_error("injected read failure");
        }
        std::lock_guard<std::mutex> lock(mutex);
        const auto it = values.find(key);
        return it == values.end() ? std::nullopt : std::optional<std::string>(it->second);
    }
    std::vector<std::optional<std::string>> GetMany(const std::vector<std::string>& keys) override {
        std::vector<std::optional<std::string>> out;
        for (const auto& k : keys) out.push_back(Get(k));
        return out;
    }
    std::vector<std::string> GetKeysByPrefix(const std::string& prefix) override {
        std::lock_guard<std::mutex> lock(mutex);
        std::vector<std::string> out;
        for (const auto& [k, _] : values) {
            if (k.rfind(prefix, 0) == 0) out.push_back(k);
        }
        return out;
    }
    bool ItemContains(const std::string& key, const std::string& item) override {
        std::lock_guard<std::mutex> lock(mutex);
        const auto it = sets.find(key);
        return it != sets.end() && it->second.count(item) > 0;
    }
    void Set(const std::string& key, const std::string& value) override {
        std::lock_guard<std::mutex> lock(mutex);
        values[key] = value;
    }
    std::int64_t PushItems(const std::string& key, const std::vector<std::string>& items) override {
        Fail();
        std::lock_guard<std::mutex> lock(mutex);
        auto& list = lists[key];
        list.insert(list.end(), items.begin(), items.end());
        return static_cast<std::int64_t>(list.size());
    }
    std::int64_t Increment(const std::string& key, std::int64_t delta) override {
        Fail();
        std::lock_guard<std::mutex> lock(mutex);
        return counters[key] += delta;
    }
    void Expire(const std::string& key, std::int64_t ttl) override {
        std::lock_guard<std::mutex> lock(mutex);
        ttls[key] = ttl;
    }
};

Json MakeFlag(const std::string& name, const std::string& treatment, const std::string& segment = "",
              const std::vector<std::string>& sets = {}) {
    const Json matcher = segment.empty() ? Json{{"matcherType", "ALL_KEYS"}, {"negate", false}}
                                         : Json{{"matcherType", "IN_SEGMENT"},
                                                {"negate", false},
                                                {"userDefinedSegmentMatcherData", {{"segmentName", segment}}}};
    return Json{{"name", name},
                {"seed", 7},
                {"killed", false},
                {"defaultTreatment", "off"},
                {"trafficTypeName", "user"},
                {"status", "ACTIVE"},
                {"changeNumber", 5},
                {"sets", sets},
                {"algo", 2},
                {"configurations", {{"on", "{\"c\":1}"}}},
                {"conditions",
                 Json::array({Json{{"conditionType", "ROLLOUT"},
                                   {"label", "rule"},
                                   {"matcherGroup", {{"combiner", "AND"}, {"matchers", Json::array({matcher})}}},
                                   {"partitions", Json::array({Json{{"treatment", treatment}, {"size", 100}}})}}})}};
}

split::core::Event MakeEvent(const std::string& key) {
    split::core::Event e;
    e.key = key;
    e.traffic_type_name = "user";
    e.event_type_id = "click";
    e.timestamp = 5;
    e.size = 1024;
    return e;
}

RuntimeConfig MakeConfig() {
    RuntimeConfig c = ServerRuntimeConfig("pluggable-sdk-key");
    c.machine_ip = "10.0.0.1";
    c.machine_name = "host-a";
    return c;
}

}  // namespace

SPLIT_TEST(consumer_pluggable_reads_the_python_layout_with_the_prefix) {
    auto memory = std::make_shared<Memory>();
    memory->Set("pfx.SPLITIO.split.f1", MakeFlag("f1", "on").dump());
    memory->Set("SPLITIO.split.unprefixed", MakeFlag("unprefixed", "on").dump());
    memory->Set("pfx.SPLITIO.split.broken", "{not json");
    memory->Set("pfx.SPLITIO.flagSet.s1", "[\"f1\"]");
    memory->Set("pfx.SPLITIO.trafficType.user", "1");
    memory->sets["pfx.SPLITIO.segment.seg"] = {"k1"};
    PluggableBackend backend(memory, std::string("pfx"));
    auto names = backend.FlagNames();
    std::sort(names.begin(), names.end());
    CHECK((names == std::vector<std::string>{"broken", "f1"}));
    const auto flags = backend.Flags({"f1", "missing", "broken"});
    CHECK(flags.size() == 3 && flags[0] && flags[0]->name == "f1" && !flags[1] && !flags[2]);
    CHECK((backend.FlagSetMembers({"s1"}) == std::vector<std::string>{"f1"}));
    CHECK((backend.SegmentMemberships({"seg", "seg"}, "k1") == std::vector<bool>{true, true}));
    CHECK((backend.SegmentMemberships({"seg"}, "k2") == std::vector<bool>{false}));
    CHECK(backend.TrafficTypeCount("user") == 1 && backend.TrafficTypeCount("account") == 0);
}

SPLIT_TEST(consumer_pluggable_writes_set_the_ttl_only_when_they_create_the_key) {
    auto memory = std::make_shared<Memory>();
    PluggableBackend backend(memory, std::string("pfx"));
    backend.write({Write{Write::Kind::kEvents, {"a"}, {}, {}, {}},
                   Write{Write::Kind::kImpressionCounts, {}, {{"f1::0", 2}}, {}, {}}});
    CHECK((memory->ttls == std::map<std::string, std::int64_t>{{"pfx.SPLITIO.events", 3600},
                                                               {"pfx.SPLITIO.impressions.count.f1::0", 3600}}));
    memory->ttls.clear();
    backend.write({Write{Write::Kind::kEvents, {"b"}, {}, {}, {}},
                   Write{Write::Kind::kImpressionCounts, {}, {{"f1::0", 3}}, {}, {}}});
    CHECK(memory->ttls.empty());
    CHECK((memory->lists["pfx.SPLITIO.events"] == std::vector<std::string>{"a", "b"}));
    CHECK_EQ(memory->counters["pfx.SPLITIO.impressions.count.f1::0"], 5);
}

SPLIT_TEST(consumer_a_failed_write_is_retried_once_then_counted_as_dropped) {
    auto memory = std::make_shared<Memory>();
    Consumer consumer(MakeConfig(), std::make_shared<PluggableBackend>(memory, std::string("pfx")), std::nullopt);
    auto& recorder = *consumer.recorder();
    memory->fail_writes = 1;
    CHECK(recorder.RecordEvent(MakeEvent("u1"), 0));
    memory->fail_writes = 2;
    CHECK(!recorder.RecordEvent(MakeEvent("u2"), 0));
    CHECK_EQ(memory->lists["pfx.SPLITIO.events"].size(), 1u);
    CHECK_EQ(recorder.telemetry()->counter(Counter::kEventsQueued), 1);
    CHECK_EQ(recorder.telemetry()->counter(Counter::kEventsDropped), 1);
    const auto stored = Json::parse(memory->lists["pfx.SPLITIO.events"][0]);
    CHECK_EQ(stored["m"]["i"].get<std::string>(), "10.0.0.1");
    CHECK(memory->lists["pfx.SPLITIO.events"][0].rfind("{\"e\": {\"key\": \"u1\", \"trafficTypeName\": \"user\"", 0) ==
          0);
}

SPLIT_TEST(consumer_impression_counts_survive_a_failed_flush) {
    auto memory = std::make_shared<Memory>();
    auto c = MakeConfig();
    c.impressions_mode = split::core::ImpressionsMode::kNone;
    Consumer consumer(c, std::make_shared<PluggableBackend>(memory, std::nullopt), std::nullopt);
    const auto impression = [](const std::string& key) {
        split::core::DecoratedImpression d;
        d.impression.key_name = key;
        d.impression.feature = "f1";
        d.impression.treatment = "on";
        d.impression.change_number = 1;
        d.impression.time = 1000;
        return d;
    };
    consumer.recorder()->RecordTreatment(Operation::Eval(split::core::Method::kTreatment), 0,
                                         {impression("a"), impression("b")});
    memory->fail_writes = 2;
    CHECK(!consumer.recorder()->FlushCounts());
    CHECK(memory->counters.empty());
    CHECK(consumer.recorder()->FlushCounts());
    std::int64_t total = 0;
    for (const auto& [k, v] : memory->counters) {
        if (k.rfind("SPLITIO.impressions.count.f1::", 0) == 0) total += v;
    }
    CHECK_EQ(total, 2);
    CHECK(consumer.recorder()->FlushUniqueKeys());
    CHECK((memory->lists["SPLITIO.uniquekeys"] == std::vector<std::string>{"{\"f\": \"f1\", \"ks\": [\"a\", \"b\"]}"}));
}

SPLIT_TEST(consumer_a_batch_failing_part_way_is_neither_retried_nor_kept) {
    auto memory = std::make_shared<Memory>();
    auto c = MakeConfig();
    c.impressions_mode = split::core::ImpressionsMode::kNone;
    Consumer consumer(c, std::make_shared<PluggableBackend>(memory, std::nullopt), std::nullopt);
    const auto impression = [](const std::string& feature) {
        split::core::DecoratedImpression d;
        d.impression.key_name = "k";
        d.impression.feature = feature;
        d.impression.treatment = "on";
        d.impression.time = 1000;
        return d;
    };
    consumer.recorder()->RecordTreatment(Operation::Eval(split::core::Method::kTreatment), 0,
                                         {impression("f1"), impression("f2")});
    // The first count is stored, the second fails.
    memory->succeed_writes = 1;
    memory->fail_writes = 1;
    CHECK(!consumer.recorder()->FlushCounts());
    CHECK(consumer.recorder()->FlushCounts());
    std::int64_t total = 0;
    for (const auto& [k, v] : memory->counters) {
        CHECK_EQ(v, 1);
        total += v;
    }
    CHECK_EQ(total, 1);
    // Unique keys are one push, so a failure there stored nothing and is retried.
    memory->fail_writes = 1;
    CHECK(consumer.recorder()->FlushUniqueKeys());
    CHECK_EQ(memory->lists["SPLITIO.uniquekeys"].size(), 2u);
    // A batch of several writes that fails after the first is reported as uncertain.
    PluggableBackend backend(memory, std::nullopt);
    memory->succeed_writes = 1;
    memory->fail_writes = 1;
    bool uncertain = false;
    try {
        backend.write(
            {Write{Write::Kind::kEvents, {"a"}, {}, {}, {}}, Write{Write::Kind::kImpressions, {"b"}, {}, {}, {}}});
    } catch (const UncertainWriteError&) {
        uncertain = true;
    }
    CHECK(uncertain);
    CHECK_EQ(memory->lists["SPLITIO.events"].size(), 1u);
    CHECK(memory->lists["SPLITIO.impressions"].empty());
}

SPLIT_TEST(consumer_traffic_type_read_errors_are_not_cached_as_missing) {
    auto memory = std::make_shared<Memory>();
    memory->Set("SPLITIO.trafficType.user", "1");
    ConsumerStorage storage(std::make_shared<PluggableBackend>(memory, std::nullopt), Millis(60'000), {});
    memory->fail_reads = 1;
    CHECK(!storage.View()->TrafficTypeExists("user"));
    CHECK(storage.View()->TrafficTypeExists("user"));
    CHECK(!storage.View()->TrafficTypeExists("account"));
    memory->Set("SPLITIO.trafficType.account", "1");
    // A missing traffic type is cached for the TTL.
    CHECK(!storage.View()->TrafficTypeExists("account"));
}

// A StorageWrapper is application code: its exception text may quote keys or credentials, so the log says only
// that it failed, while the error passed back keeps the text.
SPLIT_TEST(consumer_storage_wrapper_exception_text_is_not_logged) {
    auto memory = std::make_shared<Memory>();
    auto lines = std::make_shared<std::vector<std::string>>();
    split::runtime::Logger logger([lines](split::runtime::LogLevel, const std::string& m) { lines->push_back(m); });
    ConsumerStorage storage(std::make_shared<PluggableBackend>(memory, std::nullopt, logger), Millis(60'000), logger);
    memory->fail_reads = 1;
    CHECK(!storage.View()->TrafficTypeExists("user"));
    bool reported = false;
    for (const auto& m : *lines) {
        CHECK(m.find("injected read failure") == std::string::npos);
        reported = reported || m.find("the storage wrapper raised an exception") != std::string::npos;
    }
    CHECK(reported);
}

SPLIT_TEST(consumer_sdk_over_a_storage_wrapper_evaluates_and_writes_back) {
    auto memory = std::make_shared<Memory>();
    memory->Set("SPLITIO.split.f1", MakeFlag("f1", "on", "seg", {"s1"}).dump());
    memory->Set("SPLITIO.split.f2", MakeFlag("f2", "v2").dump());
    memory->Set("SPLITIO.flagSet.s1", "[\"f1\"]");
    memory->Set("SPLITIO.trafficType.user", "1");
    memory->sets["SPLITIO.segment.seg"] = {"k1"};
    split::server_side::Config cfg;
    cfg.set_storage_wrapper(memory);
    cfg.set_machine_ip("10.0.0.1");
    cfg.set_machine_name("host-a");
    cfg.set_logger([](split::LogLevel, const std::string&) {});
    {
        split::server_side::SplitFactory factory("consumer-sdk-key", cfg);
        factory.BlockUntilReady(std::chrono::seconds(5));
        CHECK(factory.status().ready && factory.status().mode == split::SyncMode::kIdle);
        auto client = factory.client();
        CHECK_EQ(client.GetTreatment("k1", "f1"), "on");
        CHECK_EQ(client.GetTreatment("k2", "f1"), "off");
        CHECK_EQ(client.GetTreatmentWithConfig("k1", "f1").config.value_or(""), "{\"c\":1}");
        CHECK((client.GetTreatmentsByFlagSet("k1", "s1") == split::Treatments{{"f1", "on"}}));
        CHECK((client.GetTreatments("k9", {"f1", "f2", "nope"}) ==
               split::Treatments{{"f1", "off"}, {"f2", "v2"}, {"nope", "control"}}));
        CHECK(client.Track("k1", "user", "click", 3.5));
        auto names = factory.manager().Names();
        std::sort(names.begin(), names.end());
        CHECK((names == std::vector<std::string>{"f1", "f2"}));
        CHECK_EQ(factory.manager().Splits().size(), 2u);
        CHECK(factory.manager().Split("f2").has_value());
        factory.Destroy();
    }
    std::lock_guard<std::mutex> lock(memory->mutex);
    CHECK_EQ(memory->lists["SPLITIO.impressions"].size(), 4u);
    if (!memory->lists["SPLITIO.impressions"].empty()) {
        const auto first = Json::parse(memory->lists["SPLITIO.impressions"][0]);
        CHECK_EQ(first["i"]["k"].get<std::string>(), "k1");
        CHECK_EQ(first["i"]["f"].get<std::string>(), "f1");
        CHECK_EQ(first["m"]["n"].get<std::string>(), "host-a");
    }
    CHECK_EQ(memory->lists["SPLITIO.events"].size(), 1u);
    CHECK(memory->values.count("SPLITIO.telemetry.init::" + std::string(split::ServerSideSdkVersion()) +
                               "/host-a/10.0.0.1") == 1);
    bool latencies = false;
    for (const auto& [k, _] : memory->counters) latencies = latencies || k.find("SPLITIO.telemetry.latencies::") == 0;
    CHECK(latencies);
}

SPLIT_TEST(consumer_sdk_counts_and_logs_an_evaluation_that_throws_once_per_call) {
    auto memory = std::make_shared<Memory>();
    // A rule-based segment the storage does not hold makes the evaluation throw.
    Json broken = MakeFlag("broken", "on");
    broken["conditions"][0]["matcherGroup"]["matchers"][0] =
        Json{{"matcherType", "IN_RULE_BASED_SEGMENT"},
             {"negate", false},
             {"userDefinedSegmentMatcherData", {{"segmentName", "absent"}}}};
    memory->Set("SPLITIO.split.broken", broken.dump());
    memory->Set("SPLITIO.split.fine", MakeFlag("fine", "v").dump());
    split::server_side::Config cfg;
    cfg.set_storage_wrapper(memory);
    cfg.set_machine_ip("10.0.0.1");
    cfg.set_machine_name("host-a");
    auto errors = std::make_shared<std::vector<std::string>>();
    auto log_mutex = std::make_shared<std::mutex>();
    cfg.set_log_level(split::LogLevel::kDebug);  // every line, as before levels existed
    cfg.set_logger([errors, log_mutex](split::LogLevel level, const std::string& m) {
        std::lock_guard<std::mutex> lock(*log_mutex);
        if (level == split::LogLevel::kError) errors->push_back(m);
    });
    {
        split::server_side::SplitFactory factory("consumer-sdk-key", cfg);
        factory.BlockUntilReady(std::chrono::seconds(5));
        auto client = factory.client();
        CHECK_EQ(client.GetTreatment("k1", "broken"), "control");
        CHECK((client.GetTreatments("k1", {"broken", "fine"}) ==
               split::Treatments{{"broken", "control"}, {"fine", "v"}}));
        factory.Destroy();
    }
    {
        std::lock_guard<std::mutex> lock(*log_mutex);
        std::size_t reported = 0;
        for (const auto& m : *errors) {
            if (m.find("an exception occurred while evaluating feature flag broken (") != std::string::npos) ++reported;
        }
        CHECK_EQ(reported, 2u);  // one per evaluation that threw
        CHECK_EQ(errors->size(), 2u);
        if (errors->size() != 2u) {
            for (const auto& m : *errors) std::fprintf(stderr, "  error log: %s\n", m.c_str());
        }
    }
    std::lock_guard<std::mutex> lock(memory->mutex);
    const std::string field = std::string(split::ServerSideSdkVersion()) + "/host-a/10.0.0.1/";
    CHECK_EQ(memory->counters["SPLITIO.telemetry.exceptions::" + field + "treatment"], 1);
    CHECK_EQ(memory->counters["SPLITIO.telemetry.exceptions::" + field + "treatments"], 1);
}

SPLIT_TEST(consumer_sdk_rejects_redis_and_a_wrapper_together) {
    split::server_side::Config cfg;
    cfg.set_storage_wrapper(std::make_shared<Memory>());
    cfg.set_redis_host("localhost");
    cfg.set_logger([](split::LogLevel, const std::string&) {});
    bool threw = false;
    try {
        split::server_side::SplitFactory factory("consumer-sdk-key", cfg);
    } catch (const split::SdkError& e) {
        threw = e.kind() == split::SdkError::Kind::kStorage;
    }
    CHECK(threw);
}

// `stop` on the worker thread cannot join that thread. It only requests the stop; the thread writes what
// is pending and ends by itself, and the next `stop` from another thread, or the destructor, joins.
SPLIT_TEST(consumer_stop_from_the_ready_callback_does_not_join_its_own_thread) {
    auto memory = std::make_shared<Memory>();
    split_test::RunWithWatchdog("a stop from the consumer ready callback", 30s, [&] {
        Consumer consumer(MakeConfig(), std::make_shared<PluggableBackend>(memory, std::string("pfx")), std::nullopt);
        std::atomic<bool> called{false};
        consumer.OnReady([&] {
            consumer.stop();
            consumer.stop();  // Repeating it on the worker thread changes nothing.
            called = true;
        });
        consumer.Start();
        for (int i = 0; i < 1000 && !called.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        CHECK(called.load());
        CHECK(consumer.IsReady());
        consumer.stop();  // From this thread: joins the worker, twice.
        consumer.stop();
    });
}

SPLIT_TEST(consumer_stopped_from_the_ready_callback_is_joined_by_its_destructor) {
    auto memory = std::make_shared<Memory>();
    split_test::RunWithWatchdog("a destructor after a stop from the consumer ready callback", 30s, [&] {
        std::atomic<bool> called{false};
        {
            Consumer consumer(MakeConfig(), std::make_shared<PluggableBackend>(memory, std::string("pfx")),
                              std::nullopt);
            consumer.OnReady([&] {
                consumer.stop();
                called = true;
            });
            consumer.Start();
            for (int i = 0; i < 1000 && !called.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
            CHECK(called.load());
        }
    });
}
