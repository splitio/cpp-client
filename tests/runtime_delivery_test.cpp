#include <atomic>
#include <chrono>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#if defined(__linux__)
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#endif

#include "check.hpp"
#include "client_side/flavor.hpp"
#include "mock_server.hpp"
#include "runtime/delivery.hpp"
#include "runtime/flavor.hpp"
#include "runtime/runtime.hpp"
#include "server_config.hpp"

using namespace split::runtime;
using split::core::DecoratedImpression;
using split::core::Event;
using split::core::ImpressionsMode;
using split::core::Json;
using split::core::Method;
using split_test::MockServer;
using split_test::Request;
using split_test::Response;
using Clock = std::chrono::steady_clock;

namespace {

// Answers splitChanges with an empty page and every POST with 200, unless a rule says otherwise:
// the first `times` POSTs to `path` get `status`; `delay_ms` applies to every POST.
struct Harness {
    struct Rule {
        int status = 200;
        int times = 0;
    };
    std::mutex mutex;
    std::map<std::string, Rule> rules;
    int delay_ms = 0;
    std::vector<std::pair<LogLevel, std::string>> logs;
    MockServer server;

    Harness() : server([this](const Request& r) { return Answer(r); }) {}

    Response Answer(const Request& r) {
        if (r.method == "GET") return {200, R"({"ff":{"d":[],"s":1,"t":1},"rbs":{"d":[],"s":-1,"t":-1}})"};
        std::lock_guard<std::mutex> lock(mutex);
        auto it = rules.find(r.path);
        if (it != rules.end() && it->second.times > 0) {
            --it->second.times;
            return {it->second.status, "", delay_ms};
        }
        return {200, "", delay_ms};
    }

    // The mock server's threads read `delay_ms` under `mutex`, so the test must write it under it too.
    void SetDelay(int ms) {
        std::lock_guard<std::mutex> lock(mutex);
        delay_ms = ms;
    }

    void Fail(const std::string& path, int status, int times) {
        std::lock_guard<std::mutex> lock(mutex);
        rules[path] = Rule{status, times};
    }

    RuntimeConfig config() {
        RuntimeConfig c = ServerRuntimeConfig("sdk-key-for-tests-1234");
        c.urls = ServiceUrls::FromSplitProxy(server.Url());
        c.streaming_enabled = false;
        c.impressions_mode = ImpressionsMode::kDebug;
        c.features_refresh_rate = Millis(3'600'000);
        c.segments_refresh_rate = Millis(3'600'000);
        c.impressions_refresh_rate = Millis(3'600'000);
        c.events_push_rate = Millis(3'600'000);
        c.metrics_refresh_rate = Millis(3'600'000);
        c.flush_timeout = Millis(5000);
        c.logger = Logger([this](LogLevel level, const std::string& m) {
            std::lock_guard<std::mutex> lock(mutex);
            if (level == LogLevel::kError || level == LogLevel::kWarning) logs.emplace_back(level, m);
        });
        return c;
    }

    std::vector<Request> Posts(const std::string& path) const {
        std::vector<Request> out;
        for (auto& r : server.requests()) {
            if (r.method == "POST" && r.path == path) out.push_back(std::move(r));
        }
        return out;
    }

    std::vector<std::string> Lines(const std::string& containing) {
        std::lock_guard<std::mutex> lock(mutex);
        std::vector<std::string> out;
        for (const auto& [level, m] : logs) {
            if (m.find(containing) != std::string::npos) out.push_back(m);
        }
        return out;
    }

    template <typename F>
    bool WaitFor(F&& done, std::chrono::milliseconds timeout = std::chrono::milliseconds(5000)) {
        const auto deadline = Clock::now() + timeout;
        while (!done()) {
            if (Clock::now() > deadline) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return true;
    }
};

DecoratedImpression MakeImpression(const std::string& key) {
    split::core::Impression i;
    i.key_name = key;
    i.feature = "f1";
    i.treatment = "on";
    i.label = "rule";
    i.change_number = 7;
    i.time = 1000;
    return DecoratedImpression{i, false};
}

Event MakeEvent(const std::string& key) {
    Event e;
    e.key = key;
    e.traffic_type_name = "user";
    e.event_type_id = "click";
    e.timestamp = 5;
    e.size = 1024;
    return e;
}

std::unique_ptr<Runtime> Start(const RuntimeConfig& c) {
    auto rt = std::make_unique<Runtime>(c);
    rt->Start();
    CHECK(rt->BlockUntilReady(Millis(5000)));
    return rt;
}

Millis Stop(Runtime& rt) {
    const auto started = Clock::now();
    rt.stop();
    return std::chrono::duration_cast<Millis>(Clock::now() - started);
}

Json Body(const Request& r) { return Json::parse(r.body); }

const auto kTreatment = Operation::Eval(Method::kTreatment);

}  // namespace

// Stepping the wall clock. NTP, a VM resume or an operator can move it backwards while the SDK runs, so the
// tests below do exactly that to prove the session length and the ready time do not depend on it.
//
// On Linux the test binary defines `clock_gettime`, which `std::chrono::system_clock` calls through the PLT,
// and adds an offset to CLOCK_REALTIME only; CLOCK_MONOTONIC and every other clock pass through, so
// timeouts and sleeps are untouched. The offset is zero except inside these tests. A sanitizer runtime
// brings its own `clock_gettime`, so the stepping is left out of sanitizer builds.
#if defined(__linux__) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
#if defined(__has_feature)
#if !__has_feature(address_sanitizer) && !__has_feature(thread_sanitizer)
#define SPLIT_TEST_WALL_CLOCK_STEP 1
#endif
#else
#define SPLIT_TEST_WALL_CLOCK_STEP 1
#endif
#endif

#ifdef SPLIT_TEST_WALL_CLOCK_STEP
namespace {
std::atomic<std::int64_t> wall_clock_step_ns{0};
}  // namespace

extern "C" int clock_gettime(clockid_t id, struct timespec* ts) noexcept {
    const long rc = ::syscall(SYS_clock_gettime, id, ts);
    if (rc == 0 && id == CLOCK_REALTIME) {
        const std::int64_t ns = static_cast<std::int64_t>(ts->tv_sec) * 1'000'000'000 + ts->tv_nsec +
                                wall_clock_step_ns.load(std::memory_order_relaxed);
        ts->tv_sec = static_cast<time_t>(ns / 1'000'000'000);
        ts->tv_nsec = static_cast<long>(ns % 1'000'000'000);
    }
    return static_cast<int>(rc);
}

namespace {

// Moves the wall clock by `delta` and puts it back when the case ends, however it ends.
class WallClockStep {
public:
    WallClockStep() = default;
    WallClockStep(const WallClockStep&) = delete;
    WallClockStep& operator=(const WallClockStep&) = delete;
    ~WallClockStep() { wall_clock_step_ns.store(0); }
    void Move(Millis delta) { wall_clock_step_ns.fetch_add(delta.count() * 1'000'000); }
};

}  // namespace
#endif

// The body of the last POST to `path`, or null when there was none.
namespace {
Json LastBody(const Harness& h, const char* path) {
    const auto posts = h.Posts(path);
    return posts.empty() ? Json() : Body(posts.back());
}
}  // namespace

SPLIT_TEST(delivery_destroy_flushes_everything_in_python_format) {
    Harness h;
    auto rt = Start(h.config());
    rt->recorder()->RecordTreatment(kTreatment, 2, {MakeImpression("k1"), MakeImpression("k2")});
    CHECK(rt->recorder()->RecordEvent(MakeEvent("k1"), 1));
    // The session length is whole milliseconds on a monotonic clock, so a session shorter than 1 ms (a fast
    // build can finish this whole case in that time) reports 0. Let it last a measurable time.
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(rt->stop());

    const auto imps = h.Posts("/api/testImpressions/bulk");
    CHECK_EQ(imps.size(), static_cast<std::size_t>(1));
    if (imps.empty()) return;
    CHECK_EQ(imps[0].header("splitsdkimpressionsmode"), std::string("DEBUG"));
    const auto row = [](const char* k) {
        return Json{{"k", k}, {"t", "on"}, {"m", 1000}, {"c", 7}, {"r", "rule"}, {"b", nullptr}, {"pt", nullptr}};
    };
    CHECK(Body(imps[0]) == Json::array({Json{{"f", "f1"}, {"i", Json::array({row("k1"), row("k2")})}}}));
    const auto events = h.Posts("/api/events/bulk");
    CHECK(!events.empty() && Body(events[0]) == Json::parse(R"([{"key":"k1","trafficTypeName":"user",
        "eventTypeId":"click","value":null,"timestamp":5,"properties":null}])"));
    CHECK(h.Posts("/api/testImpressions/count").empty());  // debug mode sends no counts, as in Python
    const auto init = h.Posts("/api/v1/metrics/config");
    CHECK_EQ(init.size(), static_cast<std::size_t>(1));
    CHECK(!init.empty() && Body(init[0])["iM"] == 1);
    const auto usage = h.Posts("/api/v1/metrics/usage");
    CHECK(!usage.empty());
    if (usage.empty()) return;
    const Json stats = Body(usage.back());
    CHECK(stats["iQ"] == 2);
    CHECK(stats["eQ"] == 1);
    int nonzero = 0;
    for (const auto& v : stats["mL"]["t"]) nonzero += v != 0 ? 1 : 0;
    CHECK_EQ(nonzero, 1);
    CHECK(stats["sL"].get<std::int64_t>() >= 5);
}

SPLIT_TEST(delivery_full_queue_flushes_early_and_failed_bulk_is_retried) {
    Harness h;
    h.Fail("/api/events/bulk", 500, 1);
    RuntimeConfig c = h.config();
    c.events_queue_size = 2;
    auto rt = Start(c);
    CHECK(rt->recorder()->RecordEvent(MakeEvent("a"), 1));
    CHECK(rt->recorder()->RecordEvent(MakeEvent("b"), 1));
    CHECK(h.WaitFor([&] { return !h.Posts("/api/events/bulk").empty(); }, std::chrono::milliseconds(3000)));
    CHECK_EQ(h.Posts("/api/events/bulk").size(), static_cast<std::size_t>(1));
    CHECK(rt->recorder()->RecordEvent(MakeEvent("c"), 1));
    const auto telemetry = rt->telemetry();
    Stop(*rt);
    const auto all = h.Posts("/api/events/bulk");
    std::vector<std::string> keys;
    for (const auto& e : Body(all.back())) keys.push_back(e["key"]);
    CHECK(keys == (std::vector<std::string>{"a", "b", "c"}));  // failed bulk resent first, nothing lost
    CHECK_EQ(telemetry->counter(Counter::kEventsDropped), static_cast<std::int64_t>(0));
}

SPLIT_TEST(delivery_flush_on_destroy_is_bounded_by_timeout) {
    Harness h;
    h.SetDelay(10'000);
    RuntimeConfig c = h.config();
    c.flush_timeout = Millis(300);
    c.read_timeout = Millis(30'000);
    auto rt = Start(c);
    rt->recorder()->RecordTreatment(kTreatment, 1, {MakeImpression("k1"), MakeImpression("k2")});
    CHECK(rt->recorder()->RecordEvent(MakeEvent("e1"), 1));
    CHECK(rt->recorder()->RecordEvent(MakeEvent("e2"), 1));
    CHECK(rt->recorder()->RecordEvent(MakeEvent("e3"), 1));
    const Millis took = Stop(*rt);
    CHECK(took < Millis(3000));
    const auto lines = h.Lines("timed out");
    CHECK_EQ(lines.size(), static_cast<std::size_t>(1));
    // The warning counts the bulks that were in flight.
    CHECK(!lines.empty() && lines[0].find("2 impressions, 3 events") != std::string::npos);
}

// The delivery thread can be inside the init-config post and its retry waits (0.5 s, then 1 s) when the
// factory is destroyed. Stopping ends those at once, and the final flush has a full timeout of its own, so
// the queued impressions still reach the server.
SPLIT_TEST(delivery_destroy_during_a_failing_config_post_still_flushes_the_queued_impressions) {
    Harness h;
    h.Fail("/api/v1/metrics/config", 503, 1000);
    RuntimeConfig c = h.config();
    c.flush_timeout = Millis(1000);
    auto rt = Start(c);
    rt->recorder()->RecordTreatment(kTreatment, 1, {MakeImpression("k1"), MakeImpression("k2")});
    // Let the delivery thread enter the config post and its first wait.
    CHECK(h.WaitFor([&] { return !h.Posts("/api/v1/metrics/config").empty(); }, std::chrono::milliseconds(3000)));
    const Millis took = Stop(*rt);
    CHECK(took < Millis(2500));
    const auto imps = h.Posts("/api/testImpressions/bulk");
    CHECK_EQ(imps.size(), static_cast<std::size_t>(1));
    CHECK(h.Lines("timed out").empty());
}

// A full queue signals a flush on every record. With a failing backend that must not turn into one failed
// POST per recorded item: the failed bulk waits for its one retry on the next scheduled run.
SPLIT_TEST(delivery_full_queue_with_a_failing_backend_does_not_post_once_per_record) {
    Harness h;
    h.Fail("/api/testImpressions/bulk", 503, 100000);
    h.Fail("/api/events/bulk", 503, 100000);
    RuntimeConfig c = h.config();
    c.impressions_queue_size = 10;
    c.impressions_bulk_size = 5;
    c.events_queue_size = 10;
    c.events_bulk_size = 5;
    c.flush_timeout = Millis(200);
    auto rt = Start(c);
    for (int i = 0; i < 1000; ++i) {
        rt->recorder()->RecordTreatment(kTreatment, 1, {MakeImpression("k" + std::to_string(i))});
        rt->recorder()->RecordEvent(MakeEvent("e" + std::to_string(i)), 1);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    // One failed post per kind so far, and no retry before the next scheduled run (an hour away).
    CHECK(h.Posts("/api/testImpressions/bulk").size() <= 3);
    CHECK(h.Posts("/api/events/bulk").size() <= 3);
    CHECK(!h.Posts("/api/testImpressions/bulk").empty());
    CHECK(!h.Posts("/api/events/bulk").empty());
    Stop(*rt);
}

SPLIT_TEST(delivery_consent_discard_clears_scheduled_retries_before_fresh_data) {
    Harness h;
    h.Fail("/api/testImpressions/bulk", 503, 100);
    h.Fail("/api/events/bulk", 503, 100);
    RuntimeConfig config = h.config();
    auto telemetry = std::make_shared<TelemetryStorage>();
    auto recorder = std::make_shared<Recorder>(config, telemetry);
    const HttpClient http(config);
    DataSync data(recorder, Senders(http, *telemetry, config, SdkMetadata::FromConfig(config)),
                  std::make_shared<InMemoryStorage>(), config, Clock::now());
    recorder->RecordTreatment(kTreatment, 1, {MakeImpression("old")});
    CHECK(recorder->RecordEvent(MakeEvent("old"), 1));
    CHECK(!data.SyncImpressions(true));
    CHECK(!data.SyncEvents(true));
    recorder->set_consent(Consent::kDeclined);
    recorder->set_consent(Consent::kGranted);
    CHECK(data.SyncImpressions(true) == std::optional<std::size_t>(0));
    CHECK(data.SyncEvents(true) == std::optional<std::size_t>(0));

    recorder->RecordTreatment(kTreatment, 1, {MakeImpression("fresh")});
    CHECK(recorder->RecordEvent(MakeEvent("fresh"), 1));
    CHECK(!data.SyncImpressions(true));
    CHECK(!data.SyncEvents(true));
    CHECK(recorder->Pending() == std::make_pair(std::size_t{1}, std::size_t{1}));
    CHECK_EQ(telemetry->counter(Counter::kImpressionsDropped), static_cast<std::int64_t>(0));
    CHECK_EQ(telemetry->counter(Counter::kEventsDropped), static_cast<std::int64_t>(0));
}

// The same, with the fresh data recorded before any run after the discard: the run that takes it is not the retry
// of the discarded bulk, so one failure keeps the fresh data for a retry of its own instead of dropping it.
SPLIT_TEST(delivery_fresh_data_after_a_consent_discard_gets_its_own_retry) {
    Harness h;
    h.Fail("/api/testImpressions/bulk", 503, 100);
    h.Fail("/api/events/bulk", 503, 100);
    RuntimeConfig config = h.config();
    auto telemetry = std::make_shared<TelemetryStorage>();
    auto recorder = std::make_shared<Recorder>(config, telemetry);
    const HttpClient http(config);
    DataSync data(recorder, Senders(http, *telemetry, config, SdkMetadata::FromConfig(config)),
                  std::make_shared<InMemoryStorage>(), config, Clock::now());
    recorder->RecordTreatment(kTreatment, 1, {MakeImpression("old")});
    CHECK(recorder->RecordEvent(MakeEvent("old"), 1));
    CHECK(!data.SyncImpressions(true));
    CHECK(!data.SyncEvents(true));
    recorder->set_consent(Consent::kDeclined);
    recorder->set_consent(Consent::kGranted);

    recorder->RecordTreatment(kTreatment, 1, {MakeImpression("fresh")});
    CHECK(recorder->RecordEvent(MakeEvent("fresh"), 1));
    CHECK(!data.SyncImpressions(true));
    CHECK(!data.SyncEvents(true));
    CHECK(recorder->Pending() == std::make_pair(std::size_t{1}, std::size_t{1}));
    CHECK_EQ(telemetry->counter(Counter::kImpressionsDropped), static_cast<std::int64_t>(0));
    CHECK_EQ(telemetry->counter(Counter::kEventsDropped), static_cast<std::int64_t>(0));
    CHECK(h.Lines("were dropped: the retry").empty());
    // Its retry is the next scheduled run; a second failure there drops it, as for any bulk.
    data.SyncImpressions(true);
    data.SyncEvents(true);
    CHECK(recorder->Pending() == std::make_pair(std::size_t{0}, std::size_t{0}));
    CHECK_EQ(telemetry->counter(Counter::kImpressionsDropped), static_cast<std::int64_t>(1));
    CHECK_EQ(telemetry->counter(Counter::kEventsDropped), static_cast<std::int64_t>(1));
}

// A failed bulk is retried once on the next scheduled run and then dropped, with a warning.
SPLIT_TEST(delivery_a_bulk_failing_on_its_scheduled_retry_is_dropped) {
    Harness h;
    h.Fail("/api/testImpressions/bulk", 503, 100000);
    RuntimeConfig c = h.config();
    c.impressions_refresh_rate = Millis(300);
    c.flush_timeout = Millis(200);
    auto rt = Start(c);
    rt->recorder()->RecordTreatment(kTreatment, 1, {MakeImpression("k1")});
    CHECK(h.WaitFor([&] { return h.Posts("/api/testImpressions/bulk").size() >= 2; }, Millis(3000)));
    CHECK(h.WaitFor([&] { return !h.Lines("were dropped: the retry").empty(); }, Millis(3000)));
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    CHECK_EQ(h.Posts("/api/testImpressions/bulk").size(), static_cast<std::size_t>(2));
    CHECK(rt->recorder()->Pending() == std::make_pair(std::size_t{0}, std::size_t{0}));
    Stop(*rt);
}

SPLIT_TEST(delivery_destroy_retries_every_failed_post_until_delivered) {
    Harness h;
    for (const char* p : {"/api/testImpressions/bulk", "/api/events/bulk", "/api/testImpressions/count"})
        h.Fail(p, 503, 2);
    RuntimeConfig c = h.config();
    c.impressions_mode = ImpressionsMode::kOptimized;
    auto rt = Start(c);
    rt->recorder()->RecordTreatment(kTreatment, 1, {MakeImpression("k1"), MakeImpression("k2")});
    rt->recorder()->RecordTreatment(kTreatment, 1, {MakeImpression("k1")});
    CHECK(rt->recorder()->RecordEvent(MakeEvent("e1"), 1));
    const auto recorder = rt->recorder();
    CHECK(rt->stop());
    const auto imps = h.Posts("/api/testImpressions/bulk");
    CHECK_EQ(imps.size(), static_cast<std::size_t>(3));
    CHECK(imps.size() == 3 && Body(imps[0]) == Body(imps[2]));
    const auto events = h.Posts("/api/events/bulk");
    CHECK(events.size() == 3 && Body(events[2])[0]["key"] == "e1");
    const auto counts = h.Posts("/api/testImpressions/count");
    CHECK(counts.size() == 3 && Body(counts[0]) == Body(counts[2]));
    CHECK(recorder->Pending() == std::make_pair(std::size_t{0}, std::size_t{0}));
    CHECK_EQ(recorder->telemetry().counter(Counter::kImpressionsDropped), static_cast<std::int64_t>(0));
}

// The flush threads log the failed posts through the application's logger; one that throws must not end the process
// (an exception escaping a std::thread calls std::terminate) nor stop the retries.
SPLIT_TEST(delivery_destroy_with_a_throwing_logger_still_delivers) {
    Harness h;
    for (const char* p : {"/api/testImpressions/bulk", "/api/events/bulk"}) h.Fail(p, 503, 1);
    RuntimeConfig c = h.config();
    std::atomic<int> calls{0};
    c.logger = Logger([&calls](LogLevel, const std::string&) {
        ++calls;
        throw std::runtime_error("logger failed");
    });
    auto rt = Start(c);
    rt->recorder()->RecordTreatment(kTreatment, 1, {MakeImpression("k1")});
    CHECK(rt->recorder()->RecordEvent(MakeEvent("e1"), 1));
    CHECK(rt->stop());
    CHECK(calls.load() > 0);
    CHECK_EQ(h.Posts("/api/testImpressions/bulk").size(), static_cast<std::size_t>(2));
    CHECK_EQ(h.Posts("/api/events/bulk").size(), static_cast<std::size_t>(2));
}

SPLIT_TEST(delivery_failed_unique_keys_are_kept_for_the_next_post) {
    Harness h;
    h.Fail("/api/v1/keys/ss", 500, 1);
    RuntimeConfig c = h.config();
    c.impressions_mode = ImpressionsMode::kNone;
    auto rt = Start(c);
    rt->recorder()->RecordTreatment(kTreatment, 1, {MakeImpression("k1"), MakeImpression("k2")});
    Stop(*rt);
    const auto keys = h.Posts("/api/v1/keys/ss");
    CHECK_EQ(keys.size(), static_cast<std::size_t>(2));
    CHECK(keys.size() == 2 && Body(keys[1]) == Json::parse(R"({"keys":[{"f":"f1","ks":["k1","k2"]}]})"));
}

SPLIT_TEST(delivery_permanently_rejected_bulk_is_dropped_without_blocking_newer_data) {
    Harness h;
    h.Fail("/api/events/bulk", 400, 1);
    RuntimeConfig c = h.config();
    c.events_bulk_size = 1;
    auto rt = Start(c);
    CHECK(rt->recorder()->RecordEvent(MakeEvent("bad"), 1));
    CHECK(rt->recorder()->RecordEvent(MakeEvent("good"), 1));
    const auto telemetry = rt->telemetry();
    const Millis took = Stop(*rt);
    std::vector<std::string> keys;
    for (const auto& r : h.Posts("/api/events/bulk")) keys.push_back(Body(r)[0]["key"]);
    CHECK(keys == (std::vector<std::string>{"bad", "good"}));
    CHECK_EQ(telemetry->counter(Counter::kEventsDropped), static_cast<std::int64_t>(1));
    CHECK(took < Millis(2000));
}

// Client errors (4xx except 408 and 429) are not retried: the batch is dropped after one post. 408, 429 and
// 5xx are transient and are posted again (Dart `classifyStatus`). 401 and 403 are covered below.
SPLIT_TEST(delivery_client_error_statuses_drop_the_batch_and_transient_ones_are_retried) {
    for (const int status : {400, 404, 405, 413, 422}) {
        Harness h;
        h.Fail("/api/events/bulk", status, 100);
        auto rt = Start(h.config());
        CHECK(rt->recorder()->RecordEvent(MakeEvent("e1"), 1));
        const auto telemetry = rt->telemetry();
        const auto recorder = rt->recorder();
        const Millis took = Stop(*rt);
        CHECK_EQ(h.Posts("/api/events/bulk").size(), static_cast<std::size_t>(1));
        CHECK_EQ(telemetry->counter(Counter::kEventsDropped), static_cast<std::int64_t>(1));
        CHECK(recorder->Pending() == std::make_pair(std::size_t{0}, std::size_t{0}));
        CHECK(took < Millis(2000));
    }
    for (const int status : {408, 429, 500, 503}) {
        Harness h;
        h.Fail("/api/events/bulk", status, 1);
        auto rt = Start(h.config());
        CHECK(rt->recorder()->RecordEvent(MakeEvent("e1"), 1));
        const auto telemetry = rt->telemetry();
        CHECK(rt->stop());
        CHECK_EQ(h.Posts("/api/events/bulk").size(), static_cast<std::size_t>(2));
        CHECK_EQ(telemetry->counter(Counter::kEventsDropped), static_cast<std::int64_t>(0));
    }
}

// A redirect on a POST must not turn the batch into a GET that "succeeds": the batch is not delivered, the
// redirect target is never contacted, and the batch is posted again (a 3xx is not a client error).
SPLIT_TEST(delivery_a_redirected_post_is_not_counted_as_delivered) {
    std::atomic<int> redirected{0};
    std::atomic<int> target_hits{0};
    MockServer server([&](const Request& r) -> Response {
        if (r.path == "/target") {
            ++target_hits;
            return {200, ""};
        }
        if (r.method == "GET") return {200, R"({"ff":{"d":[],"s":1,"t":1},"rbs":{"d":[],"s":-1,"t":-1}})"};
        if (r.path == "/api/events/bulk" && redirected.fetch_add(1) == 0) {
            Response moved{302, ""};
            moved.headers["Location"] = "/target";
            return moved;
        }
        return {200, ""};
    });
    RuntimeConfig c = ServerRuntimeConfig("sdk-key-for-tests-1234");
    c.urls = ServiceUrls::FromSplitProxy(server.Url());
    c.streaming_enabled = false;
    c.impressions_mode = ImpressionsMode::kDebug;
    c.features_refresh_rate = Millis(3'600'000);
    c.segments_refresh_rate = Millis(3'600'000);
    c.impressions_refresh_rate = Millis(3'600'000);
    c.events_push_rate = Millis(3'600'000);
    c.metrics_refresh_rate = Millis(3'600'000);
    c.flush_timeout = Millis(5000);
    auto rt = Start(c);
    CHECK(rt->recorder()->RecordEvent(MakeEvent("e1"), 1));
    const auto telemetry = rt->telemetry();
    CHECK(rt->stop());
    std::size_t posts = 0;
    for (const auto& r : server.requests()) posts += r.method == "POST" && r.path == "/api/events/bulk" ? 1 : 0;
    CHECK_EQ(posts, static_cast<std::size_t>(2));  // the redirected post failed and was sent again
    CHECK_EQ(target_hits.load(), 0);
    CHECK_EQ(telemetry->counter(Counter::kEventsDropped), static_cast<std::int64_t>(0));
}

SPLIT_TEST(delivery_destroy_posts_kinds_concurrently) {
    Harness h;
    RuntimeConfig c = h.config();
    c.impressions_mode = ImpressionsMode::kOptimized;
    auto rt = Start(c);
    // Let the init config go out first, then slow every post down.
    CHECK(h.WaitFor([&] { return !h.Posts("/api/v1/metrics/config").empty(); }));
    h.SetDelay(400);
    rt->recorder()->RecordTreatment(kTreatment, 1, {MakeImpression("k1"), MakeImpression("k2")});
    rt->recorder()->RecordTreatment(kTreatment, 1, {MakeImpression("k1")});
    CHECK(rt->recorder()->RecordEvent(MakeEvent("e1"), 1));
    const Millis took = Stop(*rt);
    CHECK_EQ(h.Posts("/api/testImpressions/bulk").size(), static_cast<std::size_t>(1));
    CHECK_EQ(h.Posts("/api/events/bulk").size(), static_cast<std::size_t>(1));
    CHECK_EQ(h.Posts("/api/testImpressions/count").size(), static_cast<std::size_t>(1));
    CHECK_EQ(h.Posts("/api/v1/metrics/usage").size(), static_cast<std::size_t>(1));
    CHECK(took < Millis(1600));  // sequential would be about 1600 ms
}

SPLIT_TEST(delivery_init_config_retried_without_an_error_line) {
    Harness h;
    h.Fail("/api/v1/metrics/config", 503, 1);
    auto rt = Start(h.config());
    CHECK(h.WaitFor([&] { return h.Posts("/api/v1/metrics/config").size() >= 2; }));
    CHECK(h.Lines("init config").empty());
    Stop(*rt);
    CHECK_EQ(h.Posts("/api/v1/metrics/config").size(), static_cast<std::size_t>(2));
}

SPLIT_TEST(delivery_init_config_logs_one_error_when_every_attempt_fails) {
    Harness h;
    h.Fail("/api/v1/metrics/config", 503, 5);
    auto rt = Start(h.config());
    CHECK(h.WaitFor([&] { return h.Posts("/api/v1/metrics/config").size() >= 3; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    CHECK_EQ(h.Posts("/api/v1/metrics/config").size(), static_cast<std::size_t>(3));
    const auto lines = h.Lines("Error posting init config");
    CHECK(lines.size() == 1 && lines[0].find("503") != std::string::npos);
    Stop(*rt);
    CHECK_EQ(h.Posts("/api/v1/metrics/config").size(), static_cast<std::size_t>(3));
}

SPLIT_TEST(delivery_sync_disabled_syncs_once_and_never_polls) {
    Harness h;
    RuntimeConfig c = h.config();
    c.sync_enabled = false;
    c.features_refresh_rate = Millis(20);
    c.segments_refresh_rate = Millis(20);
    auto rt = Start(c);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    std::size_t gets = 0;
    for (const auto& r : h.server.requests()) gets += r.method == "GET" ? 1 : 0;
    CHECK_EQ(gets, static_cast<std::size_t>(1));
    CHECK(rt->status().mode == SyncMode::kIdle);
    Stop(*rt);
}

SPLIT_TEST(delivery_failed_initial_sync_does_not_report_ready) {
    for (const auto status : {401, 414, 500}) {
        MockServer server([status](const Request&) { return Response{status, ""}; });
        RuntimeConfig c = ServerRuntimeConfig("sdk-key-for-tests-1234");
        c.urls = ServiceUrls::FromSplitProxy(server.Url());
        c.retry_enabled = false;
        c.streaming_enabled = false;
        Runtime runtime(c);
        std::atomic<bool> notified{false};
        runtime.OnReady([&] { notified = true; });
        runtime.Start();
        CHECK(!runtime.BlockUntilReady(Millis(100)));
        CHECK(!runtime.IsReady());
        CHECK(!notified.load());
        runtime.stop();
        for (const auto& request : server.requests()) CHECK(request.path.find("metrics/config") == std::string::npos);
    }
}

SPLIT_TEST(delivery_failed_initial_sync_recovers_through_polling) {
    std::atomic<int> failures{1};
    MockServer server([&](const Request& r) {
        if (r.method != "GET") return Response{200, ""};
        if (failures > 0) {
            --failures;
            return Response{500, ""};
        }
        return Response{200, R"({"ff":{"d":[],"s":1,"t":1},"rbs":{"d":[],"s":-1,"t":-1}})"};
    });
    RuntimeConfig c = ServerRuntimeConfig("sdk-key-for-tests-1234");
    c.urls = ServiceUrls::FromSplitProxy(server.Url());
    c.retry_enabled = false;
    c.streaming_enabled = false;
    c.features_refresh_rate = Millis(50);
    c.segments_refresh_rate = Millis(3'600'000);
    c.flush_timeout = Millis(500);
    Runtime runtime(c);
    std::atomic<int> notified{0};
    runtime.OnReady([&] { ++notified; });
    runtime.Start();
    CHECK(runtime.BlockUntilReady(Millis(5000)));
    const auto ready_at = server.Requests("splitChanges").size();
    CHECK(ready_at >= 2u);
    const auto deadline = Clock::now() + std::chrono::seconds(5);
    while (server.Requests("splitChanges").size() < ready_at + 2 && Clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(server.Requests("splitChanges").size() >= ready_at + 2);
    CHECK_EQ(notified.load(), 1);
    CHECK(runtime.status().mode == SyncMode::kPolling);
    runtime.stop();
    CHECK_EQ(server.Requests("metrics/config").size(), 1u);
}

SPLIT_TEST(delivery_uri_too_long_stops_synchronization_with_an_error) {
    MockServer server([](const Request& r) { return Response{r.method == "GET" ? 414 : 200, ""}; });
    std::mutex mutex;
    std::vector<std::string> errors;
    RuntimeConfig c = ServerRuntimeConfig("sdk-key-for-tests-1234");
    c.urls = ServiceUrls::FromSplitProxy(server.Url());
    c.urls.streaming = server.Url();
    c.features_refresh_rate = Millis(20);
    c.segments_refresh_rate = Millis(20);
    c.logger = Logger([&](LogLevel level, const std::string& m) {
        std::lock_guard<std::mutex> lock(mutex);
        if (level == LogLevel::kError) errors.push_back(m);
    });
    Runtime runtime(c);
    runtime.Start();
    CHECK(!runtime.BlockUntilReady(Millis(300)));
    CHECK_EQ(server.Requests("splitChanges").size(), 1u);
    CHECK(server.Requests("v2/auth").empty());
    CHECK(runtime.status().mode == SyncMode::kIdle);
    runtime.stop();
    // One request, one ERROR: the layers below log at DEBUG and the runtime reports the stop.
    const std::vector<std::string> expected{
        "Stopping synchronization: the configured flag sets make the feature flags request URI too long (HTTP 414). "
        "The SDK will not become ready; configure fewer or shorter flag sets."};
    std::lock_guard<std::mutex> lock(mutex);
    CHECK(errors == expected);
    if (errors != expected) {
        for (const auto& m : errors) std::fprintf(stderr, "  error log: %s\n", m.c_str());
    }
}

SPLIT_TEST(delivery_stop_before_start_and_twice_is_safe) {
    Harness h;
    Runtime never(h.config());
    CHECK(never.stop());
    auto rt = Start(h.config());
    CHECK(rt->stop());
    CHECK(rt->stop());
    CHECK(!rt->IsRunning());
}

SPLIT_TEST(delivery_device_unique_keys_use_client_side_endpoint_and_survive_a_failure) {
    Harness h;
    h.Fail("/api/v1/keys/cs", 503, 1);
    RuntimeConfig c = h.config();
    c.flavor = split::runtime::MakeClientSideFlavor("device-1");
    c.impressions_mode = ImpressionsMode::kNone;
    auto telemetry = std::make_shared<TelemetryStorage>();
    auto recorder = std::make_shared<Recorder>(c, telemetry);
    const HttpClient http(c);
    DataSync data(recorder, Senders(http, *telemetry, c, SdkMetadata::FromConfig(c)),
                  std::make_shared<InMemoryStorage>(), c, std::chrono::steady_clock::now());
    auto one = MakeImpression("device-1");
    auto two = MakeImpression("device-1");
    two.impression.feature = "f0";
    recorder->RecordTreatment(kTreatment, 1, {one, two, MakeImpression("someone-else")});
    CHECK(!data.SyncUniqueKeys());
    CHECK(data.SyncUniqueKeys());
    CHECK(h.Posts("/api/v1/keys/ss").empty());
    const auto posts = h.Posts("/api/v1/keys/cs");
    CHECK_EQ(posts.size(), static_cast<std::size_t>(2));
    const Json expected = Json::parse(R"({"keys":[{"k":"device-1","fs":["f0","f1"]}]})");
    for (const auto& p : posts) CHECK(Body(p) == expected);
    CHECK(data.SyncCounts());
    const auto counts = h.Posts("/api/testImpressions/count");
    CHECK(!counts.empty() && Body(counts.back())["pf"].size() == 2);
}

SPLIT_TEST(delivery_device_events_are_retried_and_foreign_keys_are_not_sent) {
    Harness h;
    h.Fail("/api/events/bulk", 500, 1);
    RuntimeConfig c = h.config();
    c.flavor = split::runtime::MakeClientSideFlavor("device-1");
    auto telemetry = std::make_shared<TelemetryStorage>();
    auto recorder = std::make_shared<Recorder>(c, telemetry);
    const HttpClient http(c);
    DataSync data(recorder, Senders(http, *telemetry, c, SdkMetadata::FromConfig(c)),
                  std::make_shared<InMemoryStorage>(), c, std::chrono::steady_clock::now());
    auto big = MakeEvent("device-1");
    big.size = kMaxEventsBytes / 2 - 1;
    CHECK(recorder->RecordEvent(big, 1));
    CHECK(!recorder->RecordEvent(MakeEvent("intruder"), 1));
    CHECK(!data.SyncEvents());
    CHECK_EQ(recorder->Pending().second, static_cast<std::size_t>(1));
    CHECK(recorder->RecordEvent(big, 1));
    CHECK(data.SyncEvents() == std::optional<std::size_t>(2));
    const auto all = h.Posts("/api/events/bulk");
    CHECK_EQ(all.size(), static_cast<std::size_t>(2));
    for (const auto& e : Body(all.back())) CHECK(e["key"] == "device-1");
    CHECK_EQ(telemetry->counter(Counter::kEventsDropped), static_cast<std::int64_t>(0));
}

SPLIT_TEST(delivery_destroy_does_not_retry_when_the_key_is_refused) {
    Harness h;
    h.Fail("/api/testImpressions/bulk", 401, 100);
    h.Fail("/api/events/bulk", 403, 100);
    std::mutex mutex;
    std::vector<std::string> warnings;
    RuntimeConfig c = h.config();
    c.logger = Logger([&](LogLevel level, const std::string& m) {
        std::lock_guard<std::mutex> lock(mutex);
        if (level == LogLevel::kError && m.find("Flushing queued data on destroy") != std::string::npos) {
            warnings.push_back(m);
        }
    });
    auto rt = Start(c);
    rt->recorder()->RecordTreatment(kTreatment, 1, {MakeImpression("k1"), MakeImpression("k2")});
    CHECK(rt->recorder()->RecordEvent(MakeEvent("e1"), 1));
    const auto recorder = rt->recorder();
    const auto started = Clock::now();
    CHECK(!rt->stop());
    // Retrying a refused key until the 5 s flush timeout cannot succeed, so each kind is posted once.
    CHECK(Clock::now() - started < std::chrono::milliseconds(2500));
    CHECK_EQ(h.Posts("/api/testImpressions/bulk").size(), static_cast<std::size_t>(1));
    CHECK_EQ(h.Posts("/api/events/bulk").size(), static_cast<std::size_t>(1));
    // The data is kept, not dropped.
    CHECK(recorder->Pending() == std::make_pair(std::size_t{2}, std::size_t{1}));
    CHECK_EQ(recorder->telemetry().counter(Counter::kImpressionsDropped), static_cast<std::int64_t>(0));
    // One warning, naming the refused key as the cause rather than a timeout.
    std::lock_guard<std::mutex> lock(mutex);
    CHECK_EQ(warnings.size(), static_cast<std::size_t>(1));
    if (!warnings.empty()) {
        CHECK(warnings[0].find("timed out") == std::string::npos);
        CHECK(warnings[0].find("impressions: the SDK key was refused") != std::string::npos);
        CHECK(warnings[0].find("events: the SDK key was refused") != std::string::npos);
    }
}

SPLIT_TEST(delivery_destroy_during_streaming_authentication_logs_no_error) {
    std::mutex mutex;
    std::vector<std::string> errors;
    MockServer server([](const Request& r) -> Response {
        if (r.path.find("/v2/auth") != std::string::npos) return {200, "{}", 10'000};
        return {200, R"({"ff":{"d":[],"s":1,"t":1},"rbs":{"d":[],"s":-1,"t":-1}})"};
    });
    RuntimeConfig c = ServerRuntimeConfig("sdk-key-for-tests-1234");
    c.urls = ServiceUrls::FromSplitProxy(server.Url());
    c.streaming_enabled = true;
    c.read_timeout = Millis(30'000);
    c.logger = Logger([&](LogLevel level, const std::string& m) {
        std::lock_guard<std::mutex> lock(mutex);
        if (level == LogLevel::kError) errors.push_back(m);
    });
    auto rt = Start(c);
    const auto asked = [&] {
        for (const auto& r : server.requests()) {
            if (r.path.find("/v2/auth") != std::string::npos) return true;
        }
        return false;
    };
    const auto deadline = Clock::now() + std::chrono::milliseconds(5000);
    while (!asked() && Clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(asked());
    const auto started = Clock::now();
    rt->stop();
    CHECK(Clock::now() - started < std::chrono::milliseconds(4000));
    std::lock_guard<std::mutex> lock(mutex);
    for (const auto& e : errors) std::fprintf(stderr, "unexpected error line: %s\n", e.c_str());
    CHECK(errors.empty());
}

// The session length counts from the factory's creation on a monotonic clock, so it is what the caller waited and
// not what the wall clock says.
SPLIT_TEST(delivery_session_length_comes_from_the_start_time_it_is_given) {
    Harness h;
    const RuntimeConfig c = h.config();
    auto telemetry = std::make_shared<TelemetryStorage>();
    auto recorder = std::make_shared<Recorder>(c, telemetry);
    const HttpClient http(c);
    const auto started = Clock::now() - std::chrono::seconds(5);
    DataSync data(recorder, Senders(http, *telemetry, c, SdkMetadata::FromConfig(c)),
                  std::make_shared<InMemoryStorage>(), c, started);
    CHECK(data.FlushAll(Clock::now() + std::chrono::seconds(5)));
    const Json stats = LastBody(h, "/api/v1/metrics/usage");
    CHECK(stats.is_object() && stats["sL"].is_number_integer());
    if (!stats.is_object()) return;
    CHECK(stats["sL"].get<std::int64_t>() >= 5000);
    CHECK(stats["sL"].get<std::int64_t>() < 5000 + 4000);
}

SPLIT_TEST(delivery_session_length_stays_non_negative_when_the_wall_clock_steps_back) {
#ifndef SPLIT_TEST_WALL_CLOCK_STEP
    SKIP_TEST("the wall clock can only be stepped in a non-sanitizer Linux build");
#else
    Harness h;
    WallClockStep step;
    auto rt = Start(h.config());
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    step.Move(-std::chrono::hours(1));
    CHECK(rt->stop());
    const Json stats = LastBody(h, "/api/v1/metrics/usage");
    CHECK(stats.is_object() && stats["sL"].is_number_integer());
    if (!stats.is_object()) return;
    CHECK(stats["sL"].get<std::int64_t>() >= 50);
    CHECK(stats["sL"].get<std::int64_t>() < 60'000);
#endif
}

SPLIT_TEST(delivery_ready_time_stays_non_negative_when_the_wall_clock_steps_back) {
#ifndef SPLIT_TEST_WALL_CLOCK_STEP
    SKIP_TEST("the wall clock can only be stepped in a non-sanitizer Linux build");
#else
    Harness h;
    WallClockStep step;
    Runtime rt(h.config());
    step.Move(-std::chrono::hours(1));
    rt.Start();
    CHECK(rt.BlockUntilReady(Millis(5000)));
    CHECK(rt.stop());
    const Json init = LastBody(h, "/api/v1/metrics/config");
    CHECK(init.is_object() && init["tR"].is_number_integer());
    if (!init.is_object()) return;
    CHECK(init["tR"].get<std::int64_t>() >= 0);
    CHECK(init["tR"].get<std::int64_t>() < 60'000);
#endif
}

namespace {

// Unique keys whose bodies cannot be built: an exception that is not an ApiError.
class ThrowingUniqueKeys : public UniqueKeysFormat {
public:
    const char* Path() const override { return "/v1/keys/ss"; }
    std::vector<Json> Bulks(split::core::UniqueKeysTracker::Keys, std::size_t) const override {
        throw std::runtime_error("cannot build the body");
    }
    std::size_t Restore(const Json&, split::core::UniqueKeysTracker&) const override { return 0; }
};

// The server-side flavor, with unique keys that throw.
class ThrowingKeysFlavor : public Flavor {
public:
    explicit ThrowingKeysFlavor(std::shared_ptr<const Flavor> base) : base_(std::move(base)) {}
    bool Serves(const std::string& key) const override { return base_->Serves(key); }
    std::string CacheIdentity() const override { return base_->CacheIdentity(); }
    bool ReportsHost() const override { return base_->ReportsHost(); }
    const UniqueKeysFormat& UniqueKeys() const override { return keys_; }
    const char* SegmentsRateField() const override { return base_->SegmentsRateField(); }
    void AddAuthQuery(Query& query) const override { base_->AddAuthQuery(query); }
    const char* StreamPath() const override { return base_->StreamPath(); }
    void AddStreamQuery(Query& query, const Headers& headers) const override { base_->AddStreamQuery(query, headers); }
    RecordingLimits recording_limits() const override { return base_->recording_limits(); }
    split::core::AttributeRules attribute_rules() const override { return base_->attribute_rules(); }
    Millis DefaultPollRate() const override { return base_->DefaultPollRate(); }
    bool EnforcesRateMinimums() const override { return base_->EnforcesRateMinimums(); }
    InitialSyncRetry InitialSyncRetryPolicy() const override { return base_->InitialSyncRetryPolicy(); }
    std::shared_ptr<InMemoryStorage> MakeStorage(FlagSetsFilter filter) const override {
        return base_->MakeStorage(std::move(filter));
    }
    std::unique_ptr<SegmentFeed> MakeSegmentFeed(SyncContext& sync, const HttpClient& http, const std::string& base_url,
                                                 const SdkMetadata& metadata) const override {
        return base_->MakeSegmentFeed(sync, http, base_url, metadata);
    }

private:
    std::shared_ptr<const Flavor> base_;
    ThrowingUniqueKeys keys_;
};

}  // namespace

// An exception in the final flush is reported once, naming the kind that failed, and is not called a timeout.
SPLIT_TEST(delivery_final_flush_exception_is_logged_once_with_its_kind_and_not_as_a_timeout) {
    Harness h;
    RuntimeConfig c = h.config();
    c.impressions_mode = ImpressionsMode::kNone;
    c.flavor = std::make_shared<ThrowingKeysFlavor>(c.flavor);
    auto rt = Start(c);
    rt->recorder()->RecordTreatment(kTreatment, 1, {MakeImpression("k1")});
    const Millis took = Stop(*rt);
    CHECK(took < Millis(4000));
    CHECK_EQ(h.Lines("cannot build the body").size(), static_cast<std::size_t>(1));
    CHECK_EQ(h.Lines("Flushing queued data on destroy failed (unique keys: cannot build the body)").size(),
             static_cast<std::size_t>(1));
    CHECK(h.Lines("timed out").empty());
}

SPLIT_TEST(delivery_polling_reports_each_failed_flag_fetch_with_one_error) {
    std::atomic<int> flag_fetches{0};
    MockServer server([&](const Request& r) -> Response {
        if (r.method == "GET" && r.path.find("splitChanges") != std::string::npos && flag_fetches.fetch_add(1) > 0) {
            return {414, ""};
        }
        if (r.method == "GET") return {200, R"({"ff":{"d":[],"s":1,"t":1},"rbs":{"d":[],"s":-1,"t":-1}})"};
        return {200, ""};
    });
    std::mutex mutex;
    std::vector<std::string> errors;
    RuntimeConfig c = ServerRuntimeConfig("sdk-key-for-tests-1234");
    c.urls = ServiceUrls::FromSplitProxy(server.Url());
    c.streaming_enabled = false;
    c.features_refresh_rate = Millis(20);
    c.segments_refresh_rate = Millis(3'600'000);
    c.logger = Logger([&](LogLevel level, const std::string& m) {
        std::lock_guard<std::mutex> lock(mutex);
        if (level == LogLevel::kError) errors.push_back(m);
    });
    Runtime runtime(c);
    runtime.Start();
    CHECK(runtime.BlockUntilReady(Millis(2000)));
    for (int i = 0; i < 200 && flag_fetches.load() < 3; ++i) std::this_thread::sleep_for(Millis(10));
    runtime.stop();
    // Every failed poll is one ERROR from the polling loop; the fetch layers below log at DEBUG.
    const int failed = flag_fetches.load() - 1;
    CHECK(failed >= 2);
    std::lock_guard<std::mutex> lock(mutex);
    // A poll still in flight when stop() aborts it may end without a report.
    CHECK(errors.size() + 1 >= static_cast<std::size_t>(failed));
    CHECK(errors.size() <= static_cast<std::size_t>(failed));
    for (const auto& m : errors) {
        const std::string want =
            "sync: Polling feature flags failed: the configured flag sets make the request URI too long (HTTP 414); "
            "configure fewer or shorter flag sets.";
        CHECK_EQ(m, want);
        if (m != want) std::fprintf(stderr, "  error log: %s\n", m.c_str());
    }
}
