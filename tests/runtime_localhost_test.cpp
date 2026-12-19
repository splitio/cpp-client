// Localhost mode on its own, below the public API: static YAML and legacy files, JSON files that load in
// the background and refresh, segment files, files that are missing or invalid, and stopping early.
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "check.hpp"
#include "core/json.hpp"
#include "server_side/localhost.hpp"
#include "watchdog.hpp"

using namespace std::chrono_literals;
using namespace split::runtime;
using split::core::Json;

namespace {

Json MakeFlag(const std::string& name, const std::string& segment = {}) {
    Json matcher{{"keySelector", {{"trafficType", "user"}}}, {"matcherType", "ALL_KEYS"}, {"negate", false}};
    if (!segment.empty()) {
        matcher = Json{{"keySelector", {{"trafficType", "user"}}},
                       {"matcherType", "IN_SEGMENT"},
                       {"negate", false},
                       {"userDefinedSegmentMatcherData", {{"segmentName", segment}}}};
    }
    return Json{
        {"trafficTypeName", "user"},
        {"name", name},
        {"trafficAllocation", 100},
        {"trafficAllocationSeed", 1},
        {"seed", 1},
        {"status", "ACTIVE"},
        {"killed", false},
        {"defaultTreatment", "off"},
        {"changeNumber", 10},
        {"algo", 2},
        {"configurations", Json::object()},
        {"sets", Json::array()},
        {"impressionsDisabled", false},
        {"prerequisites", Json::array()},
        {"conditions", Json::array({Json{{"conditionType", "ROLLOUT"},
                                         {"matcherGroup", {{"combiner", "AND"}, {"matchers", {matcher}}}},
                                         {"partitions", Json::array({Json{{"treatment", "on"}, {"size", 100}}})},
                                         {"label", "rule"}}})}};
}

Json MakeRbs(const std::string& name) {
    return Json{{"changeNumber", 10},
                {"name", name},
                {"status", "ACTIVE"},
                {"trafficTypeName", "user"},
                {"excluded", {{"keys", Json::array()}, {"segments", Json::array()}}},
                {"conditions", Json::array()}};
}

std::string Definitions(const std::vector<Json>& flags, std::int64_t till, const std::vector<Json>& rbs = {},
                        std::int64_t rbs_till = -1) {
    return Json{{"ff", {{"d", flags}, {"s", -1}, {"t", till}}}, {"rbs", {{"d", rbs}, {"s", -1}, {"t", rbs_till}}}}
        .dump();
}

std::string SegmentFileJson(const std::string& name, const std::vector<std::string>& added,
                            const std::vector<std::string>& removed, std::int64_t till) {
    return Json{{"name", name}, {"added", added}, {"removed", removed}, {"till", till}}.dump();
}

// A temporary directory with the files of one test, and the logs and events the Localhost reported.
struct Setup {
    std::filesystem::path dir;
    std::mutex mutex;
    std::vector<std::string> logs;
    std::vector<LogLevel> levels;
    std::vector<std::pair<InternalEvent, NameSet>> events;

    Setup() {
        static std::atomic<int> n{0};
        dir = std::filesystem::temp_directory_path() /
              ("split-localhost-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
               "-" + std::to_string(n++));
        std::filesystem::create_directories(dir);
    }
    ~Setup() {
        std::error_code ignored;
        std::filesystem::remove_all(dir, ignored);
    }

    void Write(const std::string& file, const std::string& text) {
        std::ofstream(dir / file, std::ios::binary) << text;
    }

    LocalhostConfig Config(const std::string& file) {
        LocalhostConfig config;
        config.split_file = (dir / file).string();
        config.segment_directory = dir.string();
        return config;
    }

    Logger MakeLogger() {
        return Logger([this](LogLevel level, const std::string& message) {
            std::lock_guard<std::mutex> lock(mutex);
            logs.push_back(message);
            levels.push_back(level);
        });
    }

    EventSink MakeSink() {
        return [this](InternalEvent event, const NameSet& names) {
            std::lock_guard<std::mutex> lock(mutex);
            events.emplace_back(event, names);
        };
    }

    bool Logged(const std::string& text) {
        std::lock_guard<std::mutex> lock(mutex);
        for (const auto& line : logs) {
            if (line.find(text) != std::string::npos) return true;
        }
        return false;
    }

    bool LoggedAt(LogLevel level, const std::string& text) {
        std::lock_guard<std::mutex> lock(mutex);
        for (std::size_t i = 0; i < logs.size(); ++i) {
            if (levels[i] == level && logs[i].find(text) != std::string::npos) return true;
        }
        return false;
    }

    std::size_t EventCount(InternalEvent event) {
        std::lock_guard<std::mutex> lock(mutex);
        std::size_t count = 0;
        for (const auto& e : events) count += e.first == event ? 1 : 0;
        return count;
    }

    bool HasEvent(InternalEvent event, const std::string& name) {
        std::lock_guard<std::mutex> lock(mutex);
        for (const auto& e : events) {
            if (e.first == event && e.second.count(name) > 0) return true;
        }
        return false;
    }
};

SyncTimings FastTimings(unsigned retries = 3) {
    SyncTimings timings;
    timings.on_demand_base = 1ms;
    timings.flags_on_demand_max = 2ms;
    timings.on_demand_retries = retries;
    return timings;
}

template <typename F>
bool WaitUntil(F ready) {
    for (int i = 0; i < 500; ++i) {
        if (ready()) return true;
        std::this_thread::sleep_for(10ms);
    }
    return ready();
}

}  // namespace

SPLIT_TEST(localhost_yaml_file_loads_on_start_and_never_refreshes) {
    Setup s;
    s.Write("flags.yaml", "- f1:\n    treatment: on\n- f2:\n    treatment: off\n");
    Localhost localhost(s.Config("flags.yaml"), s.MakeSink(), s.MakeLogger());
    std::atomic<int> ready_calls{0};
    localhost.OnReady([&] { ++ready_calls; });
    CHECK(!localhost.IsReady());
    localhost.Start();
    CHECK(localhost.IsReady());
    CHECK(localhost.BlockUntilReady(1ms));
    CHECK_EQ(ready_calls.load(), 1);
    CHECK_EQ(localhost.snapshot()->FlagCount(), std::size_t{2});
    CHECK(s.HasEvent(InternalEvent::kFlagsUpdated, "f1"));
    CHECK(s.Logged("Synchronizing feature flags now."));

    // A second Start does nothing, and a refresh does not re-read a YAML file.
    localhost.Start();
    s.Write("flags.yaml", "- f3:\n    treatment: on\n");
    localhost.Refresh();
    CHECK_EQ(localhost.snapshot()->FlagCount(), std::size_t{2});
    CHECK_EQ(ready_calls.load(), 1);
    localhost.stop();
    localhost.stop();
}

SPLIT_TEST(localhost_legacy_file_loads_on_start) {
    Setup s;
    s.Write("flags.split", "# comment\na on\nb off\n");
    Localhost localhost(s.Config("flags.split"), s.MakeSink(), s.MakeLogger());
    localhost.Start();
    CHECK(localhost.IsReady());
    CHECK_EQ(localhost.snapshot()->FlagCount(), std::size_t{2});
    CHECK(localhost.snapshot()->flag("a") != nullptr);
}

SPLIT_TEST(localhost_static_file_that_is_missing_or_invalid_throws_a_localhost_error) {
    Setup s;
    bool missing = false;
    {
        Localhost localhost(s.Config("absent.yaml"), s.MakeSink(), s.MakeLogger());
        try {
            localhost.Start();
        } catch (const LocalhostError& e) {
            missing = std::string(e.what()).find("Make sure it's readable") != std::string::npos;
        }
        CHECK(!localhost.IsReady());
    }
    CHECK(missing);

    s.Write("broken.yaml", "- f: [unterminated\n");
    bool invalid = false;
    {
        Localhost localhost(s.Config("broken.yaml"), s.MakeSink(), s.MakeLogger());
        try {
            localhost.Start();
        } catch (const LocalhostError&) {
            invalid = true;
        }
    }
    CHECK(invalid);
}

SPLIT_TEST(localhost_json_file_loads_flags_and_the_segments_they_use) {
    Setup s;
    s.Write("flags.json", Definitions({MakeFlag("f1", "beta"), MakeFlag("f2")}, 10));
    s.Write("beta.json", SegmentFileJson("beta", {"u1", "u2"}, {}, 5));
    Localhost localhost(s.Config("flags.json"), s.MakeSink(), s.MakeLogger());
    std::atomic<int> ready_calls{0};
    localhost.OnReady([&] { ++ready_calls; });
    localhost.Start();
    CHECK(localhost.BlockUntilReady(5s));
    // Ready is set before the callback runs, so wait for the callback.
    CHECK(WaitUntil([&] { return ready_calls.load() == 1; }));
    const auto snapshot = localhost.snapshot();
    CHECK_EQ(snapshot->FlagCount(), std::size_t{2});
    CHECK_EQ(*snapshot->SegmentChangeNumber("beta"), std::int64_t{5});
    CHECK(snapshot->SegmentContains("beta", "u1"));
    CHECK(!snapshot->SegmentContains("beta", "u9"));
    CHECK(s.HasEvent(InternalEvent::kFlagsUpdated, "f1"));
    CHECK(s.HasEvent(InternalEvent::kSegmentsUpdated, "beta"));
    localhost.stop();
    CHECK(localhost.status().mode == SyncMode::kIdle);
}

SPLIT_TEST(localhost_refresh_applies_changes_and_skips_unchanged_files) {
    Setup s;
    s.Write("flags.json", Definitions({MakeFlag("f1", "beta")}, 10));
    s.Write("beta.json", SegmentFileJson("beta", {"u1"}, {}, 5));
    Localhost localhost(s.Config("flags.json"), s.MakeSink(), s.MakeLogger());
    localhost.Start();
    CHECK(localhost.BlockUntilReady(5s));
    const auto flag_events = s.EventCount(InternalEvent::kFlagsUpdated);
    const auto segment_events = s.EventCount(InternalEvent::kSegmentsUpdated);

    // Nothing changed on disk: nothing is applied or reported.
    localhost.Refresh();
    CHECK_EQ(s.EventCount(InternalEvent::kFlagsUpdated), flag_events);
    CHECK_EQ(s.EventCount(InternalEvent::kSegmentsUpdated), segment_events);

    // A new flag and a segment that gains and loses members.
    s.Write("flags.json", Definitions({MakeFlag("f1", "beta"), MakeFlag("f3")}, 20));
    s.Write("beta.json", SegmentFileJson("beta", {"u2"}, {"u1"}, 6));
    localhost.Refresh();
    CHECK(localhost.snapshot()->flag("f3") != nullptr);
    CHECK(s.HasEvent(InternalEvent::kFlagsUpdated, "f3"));
    CHECK(localhost.snapshot()->SegmentContains("beta", "u2"));
    CHECK(!localhost.snapshot()->SegmentContains("beta", "u1"));
    CHECK_EQ(s.EventCount(InternalEvent::kSegmentsUpdated), segment_events + 1);

    // A segment file older than what is stored is left alone.
    s.Write("beta.json", SegmentFileJson("beta", {"old"}, {}, 3));
    localhost.Refresh();
    CHECK(!localhost.snapshot()->SegmentContains("beta", "old"));
    CHECK(localhost.snapshot()->SegmentContains("beta", "u2"));
    CHECK(s.Logged("beta.json has till 3, older than the loaded change number 6; it is ignored."));

    // A flag file whose `till` is older than the stored change number is ignored.
    s.Write("flags.json", Definitions({MakeFlag("f1", "beta")}, 5));
    localhost.Refresh();
    CHECK(localhost.snapshot()->flag("f3") != nullptr);
    CHECK(s.Logged("have till 5, older than the loaded change number 20; they are ignored."));
    localhost.stop();
}

SPLIT_TEST(localhost_a_segment_file_naming_another_segment_is_reported) {
    Setup s;
    s.Write("flags.json", Definitions({MakeFlag("f1", "beta")}, 10));
    s.Write("beta.json", SegmentFileJson("gamma", {"u1"}, {}, 5));
    Localhost localhost(s.Config("flags.json"), s.MakeSink(), s.MakeLogger());
    localhost.Start();
    CHECK(localhost.BlockUntilReady(5s));
    CHECK(s.Logged("names the segment gamma, not beta"));
    localhost.stop();
}

SPLIT_TEST(localhost_refresh_keeps_the_flags_when_the_file_becomes_invalid_and_recovers) {
    Setup s;
    s.Write("flags.json", Definitions({MakeFlag("f1")}, 10));
    Localhost localhost(s.Config("flags.json"), s.MakeSink(), s.MakeLogger());
    localhost.Start();
    CHECK(localhost.BlockUntilReady(5s));

    s.Write("flags.json", "{ not json");
    localhost.Refresh();
    CHECK(s.Logged("Failed syncing feature flags"));
    CHECK(localhost.snapshot()->flag("f1") != nullptr);

    std::filesystem::remove(s.dir / "flags.json");
    localhost.Refresh();
    CHECK(localhost.snapshot()->flag("f1") != nullptr);

    s.Write("flags.json", Definitions({MakeFlag("f1"), MakeFlag("f4")}, 30));
    localhost.Refresh();
    CHECK(localhost.snapshot()->flag("f4") != nullptr);
    localhost.stop();
}

SPLIT_TEST(localhost_json_ignores_items_that_cannot_be_parsed_and_applies_rule_based_segments) {
    Setup s;
    Json broken_flag = MakeFlag("broken");
    broken_flag["prerequisites"] = "not a list";
    Json broken_rbs = MakeRbs("rb-broken");
    broken_rbs["excluded"] = "not an object";
    s.Write("flags.json", Definitions({MakeFlag("good"), broken_flag}, 10, {MakeRbs("rb1"), broken_rbs}, 7));
    Localhost localhost(s.Config("flags.json"), s.MakeSink(), s.MakeLogger());
    localhost.Start();
    CHECK(localhost.BlockUntilReady(5s));
    const auto snapshot = localhost.snapshot();
    CHECK(snapshot->flag("good") != nullptr);
    CHECK(snapshot->flag("broken") == nullptr);
    CHECK(snapshot->rule_based_segment("rb1") != nullptr);
    CHECK(snapshot->rule_based_segment("rb-broken") == nullptr);
    CHECK(s.Logged("Ignoring feature flag that could not be parsed"));
    CHECK(s.Logged("Ignoring rule-based segment that could not be parsed"));
    CHECK(s.EventCount(InternalEvent::kRuleBasedSegmentsUpdated) >= 1);
    localhost.stop();
}

SPLIT_TEST(localhost_a_segment_file_that_is_missing_or_invalid_is_logged_and_the_rest_still_loads) {
    Setup s;
    s.Write("flags.json", Definitions({MakeFlag("f1", "ghost"), MakeFlag("f2", "bad"), MakeFlag("f3")}, 10));
    s.Write("bad.json", "{ not json");
    Localhost localhost(s.Config("flags.json"), s.MakeSink(), s.MakeLogger());
    localhost.Start();
    CHECK(localhost.BlockUntilReady(5s));
    CHECK(localhost.snapshot()->flag("f3") != nullptr);
    CHECK(s.Logged("Could not fetch segment: ghost"));
    CHECK(s.Logged("Could not fetch segment: bad"));
    CHECK(s.Logged("Failed to synchronize one or more of these segments: "));
    CHECK(!localhost.snapshot()->SegmentChangeNumber("ghost"));
    localhost.stop();
}

SPLIT_TEST(localhost_json_file_that_never_loads_still_becomes_ready_after_the_retries) {
    Setup s;
    Localhost localhost(s.Config("absent.json"), s.MakeSink(), s.MakeLogger(), FastTimings(3));
    localhost.Start();
    CHECK(localhost.BlockUntilReady(5s));
    CHECK(s.Logged("after 3 attempts; the SDK is ready with no feature flags"));
    CHECK_EQ(localhost.snapshot()->FlagCount(), std::size_t{0});
    localhost.stop();
}

SPLIT_TEST(localhost_stop_ends_the_initial_retries_without_becoming_ready) {
    Setup s;
    SyncTimings slow;
    slow.on_demand_base = 30s;
    slow.flags_on_demand_max = 30s;
    slow.on_demand_retries = 5;
    Localhost localhost(s.Config("absent.json"), s.MakeSink(), s.MakeLogger(), slow);
    localhost.Start();
    CHECK(WaitUntil([&] { return s.Logged("(attempt 1 of 5); retrying."); }));
    const auto begin = std::chrono::steady_clock::now();
    localhost.stop();
    CHECK(std::chrono::steady_clock::now() - begin < 5s);
    CHECK(!localhost.IsReady());
}

SPLIT_TEST(localhost_background_refresh_picks_up_file_changes) {
    Setup s;
    s.Write("flags.json", Definitions({MakeFlag("f1", "beta")}, 10));
    s.Write("beta.json", SegmentFileJson("beta", {"u1"}, {}, 5));
    LocalhostConfig config = s.Config("flags.json");
    config.refresh_enabled = true;
    config.features_refresh_rate = 20ms;
    config.segments_refresh_rate = 20ms;
    Localhost localhost(config, s.MakeSink(), s.MakeLogger());
    localhost.Start();
    CHECK(localhost.BlockUntilReady(5s));
    CHECK(WaitUntil([&] { return localhost.status().mode == SyncMode::kPolling; }));

    s.Write("flags.json", Definitions({MakeFlag("f1", "beta"), MakeFlag("f9")}, 40));
    CHECK(WaitUntil([&] { return localhost.snapshot()->flag("f9") != nullptr; }));
    s.Write("beta.json", SegmentFileJson("beta", {"u7"}, {}, 9));
    CHECK(WaitUntil([&] { return localhost.snapshot()->SegmentContains("beta", "u7"); }));
    localhost.stop();
    CHECK(localhost.status().mode == SyncMode::kIdle);
}

// A flag without `seed`/`trafficAllocationSeed` gets a default one. It must not change from one refresh to the
// next, or every refresh would look like a change and re-bucket the flag.
SPLIT_TEST(localhost_json_flag_without_a_seed_is_not_reported_as_changed_by_every_refresh) {
    Setup s;
    Json flag = MakeFlag("f1");
    flag.erase("seed");
    flag.erase("trafficAllocationSeed");
    s.Write("flags.json", Definitions({flag}, 10));
    LocalhostConfig config = s.Config("flags.json");
    config.refresh_enabled = true;
    config.features_refresh_rate = 100ms;
    config.segments_refresh_rate = 100ms;
    Localhost localhost(config, s.MakeSink(), s.MakeLogger());
    localhost.Start();
    CHECK(localhost.BlockUntilReady(5s));
    const auto first = s.EventCount(InternalEvent::kFlagsUpdated);
    std::this_thread::sleep_for(1500ms);
    CHECK_EQ(s.EventCount(InternalEvent::kFlagsUpdated), first);

    Json other = MakeFlag("f2");
    other.erase("seed");
    other.erase("trafficAllocationSeed");
    s.Write("flags.json", Definitions({flag, other}, 20));
    CHECK(WaitUntil([&] { return s.EventCount(InternalEvent::kFlagsUpdated) == first + 1; }));
    // Every refresh logs its start, so it is DEBUG, not INFO.
    CHECK(s.LoggedAt(LogLevel::kDebug, "Synchronizing feature flags now."));
    CHECK(!s.LoggedAt(LogLevel::kInfo, "Synchronizing feature flags now."));
    localhost.stop();
}

// A refresh period that is not positive falls back to the default (30 s) instead of spinning at 1 ms.
SPLIT_TEST(localhost_non_positive_refresh_periods_fall_back_to_the_default) {
    Setup s;
    s.Write("flags.json", Definitions({MakeFlag("f1", "beta")}, 10));
    s.Write("beta.json", SegmentFileJson("beta", {"u1"}, {}, 5));
    LocalhostConfig config = s.Config("flags.json");
    config.refresh_enabled = true;
    config.features_refresh_rate = 0ms;
    config.segments_refresh_rate = -1ms;
    Localhost localhost(config, s.MakeSink(), s.MakeLogger());
    localhost.Start();
    CHECK(localhost.BlockUntilReady(5s));
    CHECK(s.Logged("featuresRefreshRate must be greater than 0"));
    CHECK(s.Logged("segmentsRefreshRate must be greater than 0"));
    s.Write("flags.json", Definitions({MakeFlag("f1", "beta"), MakeFlag("f9")}, 40));
    s.Write("beta.json", SegmentFileJson("beta", {"u7"}, {}, 9));
    std::this_thread::sleep_for(300ms);
    CHECK(localhost.snapshot()->flag("f9") == nullptr);
    CHECK(!localhost.snapshot()->SegmentContains("beta", "u7"));
    localhost.stop();
}

SPLIT_TEST(localhost_without_a_sink_or_ready_callback_still_loads) {
    Setup s;
    s.Write("flags.json", Definitions({MakeFlag("f1")}, 10));
    Localhost localhost(s.Config("flags.json"), nullptr, Logger());
    localhost.Start();
    CHECK(localhost.BlockUntilReady(5s));
    CHECK(localhost.snapshot()->flag("f1") != nullptr);
}

// The ready callback is user code. It runs without any SDK lock held, so it may call back into the SDK.
SPLIT_TEST(localhost_ready_callback_may_call_back_into_the_sdk_without_deadlock) {
    Setup s;
    s.Write("flags.yaml", "- f1:\n    treatment: on\n");
    split_test::RunWithWatchdog("the static localhost ready callback", 10s, [&] {
        Localhost localhost(s.Config("flags.yaml"), s.MakeSink(), s.MakeLogger());
        std::atomic<int> calls{0};
        std::atomic<bool> ready_seen{false};
        localhost.OnReady([&] {
            ++calls;
            ready_seen = localhost.IsReady();
            localhost.Start();         // Already started: nothing happens.
            localhost.OnReady([] {});  // Replaces the callback under the same mutex.
            (void)localhost.snapshot();
            localhost.stop();  // Takes the mutex Start used to hold.
        });
        localhost.Start();
        CHECK_EQ(calls.load(), 1);
        CHECK(ready_seen.load());
        CHECK(localhost.IsReady());
    });
}

// `stop` on the worker thread cannot join that thread. It only requests the stop; the next `stop` from
// another thread, or the destructor, joins.
SPLIT_TEST(localhost_stop_from_the_ready_callback_does_not_join_its_own_thread) {
    Setup s;
    s.Write("flags.json", Definitions({MakeFlag("f1")}, 10));
    split_test::RunWithWatchdog("a stop from the localhost ready callback", 30s, [&] {
        LocalhostConfig config = s.Config("flags.json");
        config.refresh_enabled = true;
        Localhost localhost(config, s.MakeSink(), s.MakeLogger());
        std::atomic<bool> called{false};
        localhost.OnReady([&] {
            localhost.stop();
            localhost.stop();  // Repeating it on the worker thread changes nothing.
            called = true;
        });
        localhost.Start();
        CHECK(WaitUntil([&] { return called.load(); }));
        CHECK(localhost.IsReady());
        localhost.stop();  // From this thread: joins the worker, twice.
        localhost.stop();
    });
}

SPLIT_TEST(localhost_stopped_from_the_ready_callback_is_joined_by_its_destructor) {
    Setup s;
    s.Write("flags.json", Definitions({MakeFlag("f1")}, 10));
    split_test::RunWithWatchdog("a destructor after a stop from the localhost ready callback", 30s, [&] {
        std::atomic<bool> called{false};
        {
            Localhost localhost(s.Config("flags.json"), s.MakeSink(), s.MakeLogger());
            localhost.OnReady([&] {
                localhost.stop();
                called = true;
            });
            localhost.Start();
            CHECK(WaitUntil([&] { return called.load(); }));
        }
    });
}
