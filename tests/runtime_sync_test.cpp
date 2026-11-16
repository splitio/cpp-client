#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "check.hpp"
#include "server_side/segment_definitions.hpp"
#include "server_side/segment_definitions.hpp"
#include "server_config.hpp"
#include "core/evaluator.hpp"
#include "mock_server.hpp"
#include "runtime/sync.hpp"

using namespace split::runtime;
using split::core::Json;
using split_test::MockServer;
using split_test::Request;
using split_test::Response;

namespace {

Json MakeFlag(const std::string& name, std::int64_t cn, const std::vector<std::string>& sets,
              const std::string& treatment, const std::string& segment = "") {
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
                {"changeNumber", cn},
                {"sets", sets},
                {"algo", 2},
                {"conditions",
                 Json::array({Json{{"conditionType", "ROLLOUT"},
                                   {"label", "rule"},
                                   {"matcherGroup", {{"combiner", "AND"}, {"matchers", Json::array({matcher})}}},
                                   {"partitions", Json::array({Json{{"treatment", treatment}, {"size", 100}}})}}})}};
}

Response Page(std::vector<Json> flags, std::int64_t s, std::int64_t t) {
    return {
        200,
        Json{{"ff", {{"d", flags}, {"s", s}, {"t", t}}}, {"rbs", {{"d", Json::array()}, {"s", -1}, {"t", -1}}}}.dump()};
}

Response MakeSegment(const std::vector<std::string>& added, std::int64_t since, std::int64_t till) {
    return {
        200,
        Json{{"name", "s1"}, {"added", added}, {"removed", Json::array()}, {"since", since}, {"till", till}}.dump()};
}

SyncTimings Fast() {
    SyncTimings t;
    t.on_demand_base = Millis(1);
    t.flags_on_demand_max = Millis(2);
    t.segments_on_demand_max = Millis(2);
    t.on_demand_retries = 3;
    t.sync_all_base = Millis(10);
    t.sync_all_max = Millis(20);
    return t;
}

struct Harness {
    std::shared_ptr<StopSignal> stop = std::make_shared<StopSignal>();
    std::shared_ptr<Health> health = std::make_shared<Health>();
    std::mutex mutex;
    std::vector<std::pair<InternalEvent, NameSet>> events;
    std::unique_ptr<SyncContext> ctx;

    explicit Harness(const MockServer& server, std::vector<std::string> sets = {}, SplitsApi::WallClock clock = {}) {
        RuntimeConfig c = ServerRuntimeConfig("sdk-key-for-tests-1234");
        c.urls = ServiceUrls::FromSplitProxy(server.Url());
        c.machine_ip = "10.1.2.3";
        c.machine_name = "test-host";
        c.flag_sets_filter = sets;
        const HttpClient http(c);
        const SdkMetadata meta = SdkMetadata::FromConfig(c);
        ctx = std::make_unique<SyncContext>(
            std::make_shared<InMemoryStorage>(FlagSetsFilter(sets)),
            std::make_shared<SplitsApi>(http, c.urls.sdk, meta, Logger{}, std::move(clock)),
            [this](InternalEvent e, const NameSet& n) {
                std::lock_guard<std::mutex> lock(mutex);
                events.emplace_back(e, n);
            },
            health, Fast(), split::core::ParseOptions{}, Logger{}, stop);
        ctx->set_segment_feed(MakeSegmentDefinitions(*ctx, SegmentsApi(http, c.urls.sdk, meta)));
    }
};

}  // namespace

SPLIT_TEST(sync_initial_sync_fetches_flags_and_segments_then_evaluates) {
    MockServer server([](const Request& r) {
        if (r.path == "/api/splitChanges") {
            return r.Param("since") == "-1" ? Page({MakeFlag("f1", 10, {}, "on", "s1")}, -1, 10) : Page({}, 10, 10);
        }
        if (r.path == "/api/segmentChanges/s1")
            return r.Param("since") == "-1" ? MakeSegment({"k1"}, -1, 5) : MakeSegment({}, 5, 5);
        return Response{404, ""};
    });
    Harness h(server);
    CHECK(h.ctx->SyncAll(true) == SyncAllResult::kSynced);
    const auto snap = h.ctx->storage().snapshot();
    const split::core::LocalEvaluator ev;
    CHECK_EQ(ev.Evaluate(*snap, "k1", std::nullopt, "f1", nullptr).treatment, std::string("on"));
    CHECK_EQ(ev.Evaluate(*snap, "k2", std::nullopt, "f1", nullptr).treatment, std::string("off"));

    const auto flags = server.Requests("splitChanges");
    CHECK_EQ(flags.size(), static_cast<std::size_t>(2));
    if (flags.empty()) return;
    CHECK_EQ(flags[0].raw_query, std::string("s=1.3&since=-1&rbSince=-1"));
    // The initial sync does not bypass caches (Dart sends no-cache only for streaming-triggered fetches).
    for (const auto& r : flags) CHECK(r.headers.count("cache-control") == 0);
    CHECK_EQ(server.Requests("segmentChanges/s1")[0].raw_query, std::string("since=-1"));
    CHECK_EQ(h.health->status().last_successful_sync.size(), static_cast<std::size_t>(2));
    bool flag_event = false, segment_event = false;
    for (const auto& [e, names] : h.events) {
        flag_event |= e == InternalEvent::kFlagsUpdated && names.count("f1") > 0;
        segment_event |= e == InternalEvent::kSegmentsUpdated && names.count("s1") > 0;
    }
    CHECK(flag_event && segment_event);
}

SPLIT_TEST(sync_flag_sets_filter_is_sent_and_applied) {
    MockServer server([](const Request& r) {
        if (r.Param("since") == "-1")
            return Page({MakeFlag("in_a", 3, {"a"}, "on"), MakeFlag("in_c", 3, {"c"}, "on")}, -1, 3);
        return Page({}, 3, 3);
    });
    Harness h(server, {"a", "b"});
    CHECK(h.ctx->SyncAll(true) == SyncAllResult::kSynced);
    const auto snap = h.ctx->storage().snapshot();
    CHECK(snap->flag("in_a") != nullptr && snap->flag("in_c") == nullptr);
    CHECK(server.Requests("splitChanges")[0].raw_query.find("sets=a%2Cb") != std::string::npos);
}

SPLIT_TEST(sync_uri_too_long_is_not_retried) {
    MockServer server([](const Request&) { return Response{414, ""}; });
    Harness h(server);
    CHECK(h.ctx->SyncAll(true) == SyncAllResult::kUriTooLong);
    CHECK(!h.ctx->synced());
    CHECK_EQ(server.Requests("splitChanges").size(), static_cast<std::size_t>(1));
}

SPLIT_TEST(sync_initial_sync_retries_until_success) {
    std::atomic<int> failures{3};
    MockServer server([&](const Request& r) {
        if (failures > 0) {
            --failures;
            return Response{500, ""};
        }
        return r.Param("since") == "-1" ? Page({MakeFlag("f", 4, {}, "on")}, -1, 4) : Page({}, 4, 4);
    });
    Harness h(server);
    std::atomic<int> notified{0};
    h.ctx->OnSynced([&] { ++notified; });
    CHECK(h.ctx->SyncAll(true) == SyncAllResult::kSynced);
    CHECK(h.ctx->SyncAll(true) == SyncAllResult::kSynced);
    CHECK_EQ(notified.load(), 1);
    CHECK(h.ctx->synced());
    CHECK(h.ctx->storage().snapshot()->flag("f") != nullptr);
    CHECK_EQ(server.Requests("splitChanges").size(), static_cast<std::size_t>(6));
}

SPLIT_TEST(sync_without_retry_gives_up_after_one_failure) {
    MockServer server([](const Request&) { return Response{500, ""}; });
    Harness h(server);
    CHECK(h.ctx->SyncAll(false) == SyncAllResult::kFailed);
    CHECK(!h.ctx->synced());
    CHECK_EQ(server.Requests("splitChanges").size(), static_cast<std::size_t>(1));
}

SPLIT_TEST(sync_proxy_400_falls_back_to_spec_1_1) {
    MockServer server([](const Request& r) {
        if (r.Param("s") == "1.3") return Response{400, ""};
        if (r.Param("since") == "-1" && !r.HasParam("rbSince")) {
            return Response{
                200, Json{{"splits", Json::array({MakeFlag("old", 2, {}, "on")})}, {"since", -1}, {"till", 2}}.dump()};
        }
        return Response{200, R"({"splits":[],"since":2,"till":2})"};
    });
    Harness h(server);
    CHECK(h.ctx->SyncAll(true) == SyncAllResult::kSynced);
    CHECK(h.ctx->storage().snapshot()->flag("old") != nullptr);
    std::vector<std::string> specs;
    for (const auto& r : server.Requests("splitChanges")) specs.push_back(r.Param("s"));
    CHECK(specs == (std::vector<std::string>{"1.3", "1.1", "1.1"}));
}

// After a day on spec 1.1, the switch back to 1.3 replaces storage, so it must ask for everything.
SPLIT_TEST(sync_proxy_spec_upgrade_reset_requests_a_full_snapshot) {
    std::atomic<bool> upgraded{false};
    MockServer server([&](const Request& r) {
        const std::string since = r.Param("since");
        if (r.Param("s") == "1.3") {
            if (!upgraded) return Response{400, ""};
            if (since == "-1") return Page({MakeFlag("a", 2, {}, "a2"), MakeFlag("b", 3, {}, "b3")}, -1, 3);
            if (since == "2") return Page({MakeFlag("b", 3, {}, "b3")}, 2, 3);
            return Page({}, 3, 3);
        }
        if (since == "-1") {
            const Json splits =
                Json::array({MakeFlag("a", 2, {}, "a2"), MakeFlag("b", 2, {}, "b2"), MakeFlag("gone", 2, {}, "x")});
            return Response{200, Json{{"splits", splits}, {"since", -1}, {"till", 2}}.dump()};
        }
        return Response{200, R"({"splits":[],"since":2,"till":2})"};
    });
    std::atomic<std::int64_t> clock{1'000'000};
    Harness h(server, {}, [&] { return clock.load(); });
    CHECK(h.ctx->SyncAll(true) == SyncAllResult::kSynced);
    CHECK(h.ctx->storage().snapshot()->flag("gone") != nullptr);

    upgraded = true;
    clock += 24LL * 60 * 60 * 1000;
    h.ctx->SynchronizeFlags(std::nullopt, std::nullopt);
    const auto snap = h.ctx->storage().snapshot();
    CHECK(snap->flag("a") != nullptr);
    CHECK(snap->flag("b") != nullptr && snap->flag("b")->change_number == 3);
    CHECK(snap->flag("gone") == nullptr);
    CHECK_EQ(snap->flag_change_number(), 3);
    const auto reqs = server.Requests("splitChanges");
    std::size_t reset = 0;
    for (std::size_t i = 0; i < reqs.size(); ++i) {
        if (reqs[i].Param("s") == "1.3" && reqs[i].Param("since") == "-1" && reqs[i].Param("rbSince") == "-1")
            reset = i;
    }
    CHECK(reset > 0);
    CHECK(reqs.size() == reset + 2 && reqs.back().raw_query == "s=1.3&since=3&rbSince=-1");

    // Only the reset clears storage; later 1.3 deltas update it.
    h.ctx->SynchronizeFlags(std::nullopt, std::nullopt);
    CHECK(h.ctx->storage().snapshot()->flag("a") != nullptr);
}

// An instant update that arrives while a proxy reset is in flight is applied after that reset, so the
// reset cannot remove it or move the change number back.
SPLIT_TEST(sync_instant_write_waits_for_an_in_flight_reset) {
    std::atomic<bool> upgraded{false};
    std::atomic<bool> reset_requested{false};
    MockServer server([&](const Request& r) {
        const std::string since = r.Param("since");
        if (r.Param("s") == "1.3") {
            if (!upgraded) return Response{400, ""};
            if (since == "-1") {
                reset_requested = true;
                Response full = Page({MakeFlag("a", 2, {}, "a2")}, -1, 3);
                full.delay_ms = 300;
                return full;
            }
            return Page({}, std::stoll(since), std::stoll(since));
        }
        if (since == "-1")
            return Response{
                200, Json{{"splits", Json::array({MakeFlag("a", 2, {}, "a2")})}, {"since", -1}, {"till", 2}}.dump()};
        return Response{200, R"({"splits":[],"since":2,"till":2})"};
    });
    std::atomic<std::int64_t> clock{1'000'000};
    Harness h(server, {}, [&] { return clock.load(); });
    CHECK(h.ctx->SyncAll(true) == SyncAllResult::kSynced);
    upgraded = true;
    clock += 24LL * 60 * 60 * 1000;
    auto fetch = std::async(std::launch::async, [&] { h.ctx->SynchronizeFlags(std::nullopt, std::nullopt); });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!reset_requested && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(Millis(1));
    CHECK(reset_requested.load());
    std::int64_t seen = -2;
    h.ctx->WithFlagLock([&] {
        seen = h.ctx->storage().snapshot()->flag_change_number();
        auto instant = split::core::Flag::FromJson(MakeFlag("instant", 4, {}, "on"), split::core::ParseOptions{});
        std::vector<split::core::Flag> flags;
        flags.push_back(std::move(instant));
        h.ctx->storage().UpdateFlags(std::move(flags), 4, false);
    });
    fetch.get();
    CHECK_EQ(seen, 3);
    const auto snap = h.ctx->storage().snapshot();
    CHECK(snap->flag("instant") != nullptr && snap->flag("a") != nullptr);
    CHECK_EQ(snap->flag_change_number(), 4);
}

SPLIT_TEST(sync_concurrent_flag_fetches_are_serialized_through_application) {
    std::atomic<int> active{0};
    std::atomic<bool> overlapped{false};
    MockServer server([&](const Request&) {
        if (++active > 1) overlapped = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        --active;
        return Page({}, -1, -1);
    });
    Harness h(server);
    std::promise<void> start;
    const auto ready = start.get_future().share();
    auto sync = [&] {
        ready.wait();
        h.ctx->SynchronizeFlags(std::nullopt, std::nullopt);
    };
    auto first = std::async(std::launch::async, sync);
    auto second = std::async(std::launch::async, sync);
    start.set_value();
    first.get();
    second.get();
    CHECK(!overlapped);
    CHECK_EQ(server.Requests("splitChanges").size(), static_cast<std::size_t>(2));
}

// SPLIT_KILL arriving while a proxy reset or an older ordinary page is in flight: the reader does not
// wait for the fetch, and the kill survives the write that follows.
SPLIT_TEST(sync_local_kill_during_in_flight_fetch_is_kept_without_blocking) {
    for (const bool reset : {true, false}) {
        std::atomic<bool> upgraded{false};
        std::atomic<bool> held{false};
        MockServer server([&](const Request& r) {
            const std::string since = r.Param("since");
            if (r.Param("s") == "1.3") {
                if (!upgraded) return Response{400, ""};
                if (since == "-1") {
                    held = true;
                    Response full = Page({MakeFlag("a", 2, {}, "a2")}, -1, 3);
                    full.delay_ms = 300;
                    return full;
                }
                return Page({}, std::stoll(since), std::stoll(since));
            }
            if (since == "-1") {
                return Response{
                    200,
                    Json{{"splits", Json::array({MakeFlag("a", 2, {}, "a2")})}, {"since", -1}, {"till", 2}}.dump()};
            }
            if (since == "2" && !reset && upgraded) {
                held = true;
                return Response{
                    200, Json{{"splits", Json::array({MakeFlag("a", 2, {}, "a2")})}, {"since", 2}, {"till", 3}}.dump(),
                    300};
            }
            return Response{
                200, Json{{"splits", Json::array()}, {"since", std::stoll(since)}, {"till", std::stoll(since)}}.dump()};
        });
        std::atomic<std::int64_t> clock{1'000'000};
        Harness h(server, {}, [&] { return clock.load(); });
        CHECK(h.ctx->SyncAll(true) == SyncAllResult::kSynced);
        upgraded = true;
        if (reset) clock += 24LL * 60 * 60 * 1000;
        auto fetch = std::async(std::launch::async, [&] { h.ctx->SynchronizeFlags(std::nullopt, std::nullopt); });
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!held && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(Millis(1));
        CHECK(held.load());
        const auto started = std::chrono::steady_clock::now();
        h.ctx->KillLocally("a", "killed", 4);
        CHECK(std::chrono::steady_clock::now() - started < std::chrono::milliseconds(100));
        fetch.get();
        const auto snap = h.ctx->storage().snapshot();
        const auto* a = snap->flag("a");
        CHECK(a != nullptr && a->killed && a->change_number == 4);
        CHECK_EQ(split::core::LocalEvaluator().Evaluate(*snap, "k", std::nullopt, "a", nullptr).treatment,
                 std::string("killed"));
        CHECK_EQ(snap->flag_change_number(), 3);
        bool killed_event = false;
        {
            std::lock_guard<std::mutex> lock(h.mutex);
            for (const auto& [e, names] : h.events)
                killed_event |= e == InternalEvent::kFlagsUpdated && names == NameSet{"a"};
        }
        CHECK(killed_event);
        // A kill older than the stored change number is ignored.
        h.ctx->KillLocally("a", "older", 1);
        CHECK_EQ(h.ctx->storage().snapshot()->flag("a")->default_treatment, std::string("killed"));
    }
}

SPLIT_TEST(sync_on_demand_fetch_bypasses_cdn_when_till_not_reached) {
    MockServer server([](const Request& r) {
        const std::string since = r.Param("since");
        if (since == "-1") return Page({}, -1, 10);
        if (since == "10" && r.Param("till") == "10") return Page({MakeFlag("late", 20, {}, "on")}, 10, 20);
        if (since == "10") return Page({}, 10, 10);
        return Page({}, 20, 20);
    });
    Harness h(server);
    h.ctx->SynchronizeFlags(20, std::nullopt);
    CHECK(h.ctx->storage().snapshot()->flag("late") != nullptr);
    const auto reqs = server.Requests("splitChanges");
    std::size_t with_till = 0;
    for (const auto& r : reqs) with_till += r.HasParam("till") ? 1 : 0;
    CHECK_EQ(with_till, static_cast<std::size_t>(2));
    CHECK_EQ(reqs.size(), static_cast<std::size_t>(6));
    CHECK(reqs.size() > 4 && reqs[4].Param("till") == "10");
}

namespace {

Json MakeRbs(const std::string& name, std::int64_t cn, const std::vector<std::string>& excluded_keys) {
    return Json{{"name", name},
                {"trafficTypeName", "user"},
                {"changeNumber", cn},
                {"status", "ACTIVE"},
                {"excluded", {{"keys", excluded_keys}, {"segments", Json::array()}}},
                {"conditions", Json::array()}};
}

Response RbsPage(std::vector<Json> flags, std::int64_t ff_s, std::int64_t ff_t, std::vector<Json> rbs,
                 std::int64_t rbs_s, std::int64_t rbs_t) {
    return {200,
            Json{{"ff", {{"d", flags}, {"s", ff_s}, {"t", ff_t}}}, {"rbs", {{"d", rbs}, {"s", rbs_s}, {"t", rbs_t}}}}
                .dump()};
}

}  // namespace

// Cursors only move forward (Dart spec 10.4): an older page (till below the stored cursor), for example
// from a stale CDN node, is discarded for flags and for rule-based segments, and does not clobber data
// that arrived in place from a streaming notification either.
SPLIT_TEST(sync_stale_flag_and_rule_based_segment_pages_are_discarded) {
    std::atomic<bool> stale{false};
    std::atomic<int> stale_served{0};
    MockServer server([&](const Request& r) {
        const std::int64_t since = std::stoll(r.Param("since"));
        const std::int64_t rbs_since = std::stoll(r.Param("rbSince"));
        if (since == -1) {
            return RbsPage({MakeFlag("f", 10, {}, "v10")}, -1, 10, {MakeRbs("r1", 5, {"kept"})}, -1, 5);
        }
        if (stale && stale_served.fetch_add(1) == 0) {
            // Older than both stored cursors, with different content.
            return RbsPage({MakeFlag("f", 3, {}, "stale")}, 2, 3, {MakeRbs("r1", 2, {"stale"})}, 1, 2);
        }
        return RbsPage({}, since, since, {}, rbs_since, rbs_since);
    });
    Harness h(server);
    CHECK(h.ctx->SyncAll(true) == SyncAllResult::kSynced);
    const split::core::LocalEvaluator ev;
    CHECK_EQ(h.ctx->storage().snapshot()->flag_change_number(), 10);
    CHECK_EQ(h.ctx->storage().snapshot()->RuleBasedSegmentChangeNumber(), 5);

    // An in-place update moves the flag cursor ahead, as a SPLIT_UPDATE notification does.
    h.ctx->WithFlagLock([&] {
        std::vector<split::core::Flag> flags;
        flags.push_back(split::core::Flag::FromJson(MakeFlag("f", 12, {}, "v12"), split::core::ParseOptions{}));
        h.ctx->storage().UpdateFlags(std::move(flags), 12, false);
    });
    stale = true;
    h.ctx->SynchronizeFlags(std::nullopt, std::nullopt);
    CHECK(stale_served.load() >= 1);
    const auto snap = h.ctx->storage().snapshot();
    CHECK_EQ(snap->flag_change_number(), 12);
    CHECK_EQ(ev.Evaluate(*snap, "k", std::nullopt, "f", nullptr).treatment, std::string("v12"));
    CHECK_EQ(snap->flag("f")->change_number, 12);
    CHECK_EQ(snap->RuleBasedSegmentChangeNumber(), 5);
    const auto* r1 = snap->rule_based_segment("r1");
    CHECK(r1 != nullptr && r1->change_number == 5 && r1->excluded_keys.count("kept") == 1 &&
          r1->excluded_keys.count("stale") == 0);
}

// 4xx statuses other than 408 and 429 cannot be fixed by asking again, so the initial sync does not retry
// them (Dart `HttpStatusAction.doNotRetry`); 408, 429 and 5xx are transient and are retried.
SPLIT_TEST(sync_client_errors_are_not_retried_by_the_initial_sync) {
    for (const int status : {400, 401, 403, 404, 405, 413, 422}) {
        MockServer server([&](const Request&) { return Response{status, ""}; });
        Harness h(server);
        CHECK(h.ctx->SyncAll(true) == SyncAllResult::kFailed);
        CHECK(!h.ctx->synced());
        // The 400 of a proxy that does not know spec 1.3 gets one request in spec 1.1; no other status
        // is asked twice.
        std::size_t spec_13 = 0;
        for (const auto& r : server.Requests("splitChanges")) spec_13 += r.Param("s") == "1.3" ? 1 : 0;
        CHECK_EQ(spec_13, static_cast<std::size_t>(1));
        CHECK(server.Requests("splitChanges").size() <= 2);
    }
    for (const int status : {408, 429, 500, 503}) {
        std::atomic<int> failures{2};
        MockServer server([&](const Request& r) {
            if (failures > 0) {
                --failures;
                return Response{status, ""};
            }
            return r.Param("since") == "-1" ? Page({MakeFlag("f", 4, {}, "on")}, -1, 4) : Page({}, 4, 4);
        });
        Harness h(server);
        CHECK(h.ctx->SyncAll(true) == SyncAllResult::kSynced);
        CHECK(server.Requests("splitChanges").size() >= 3);
    }
}

// `Cache-Control: no-cache` goes out only on fetches that a streaming notification triggered, together
// with their CDN-bypass retry; never on the initial sync or a poll cycle.
SPLIT_TEST(sync_cache_control_is_sent_only_on_streaming_triggered_flag_fetches) {
    std::atomic<int> version{1};
    MockServer server([&](const Request& r) {
        const std::int64_t since = std::stoll(r.Param("since"));
        if (since == -1) return Page({MakeFlag("f", 1, {}, "v1")}, -1, 1);
        if (since == 1 && version == 2) return Page({MakeFlag("f", 2, {}, "v2")}, 1, 2);
        return Page({}, since, since);
    });
    Harness h(server);
    CHECK(h.ctx->SyncAll(true) == SyncAllResult::kSynced);
    std::thread poller([&] { h.ctx->Poll(Millis(10), Millis(10)); });
    const auto wait_for_polls = [&](std::size_t at_least) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (server.Requests("splitChanges").size() < at_least && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(Millis(2));
        }
    };
    wait_for_polls(6);
    h.stop->RequestStop();
    poller.join();
    const auto polled = server.Requests("splitChanges");
    CHECK(polled.size() >= 6);
    for (const auto& r : polled) CHECK(r.headers.count("cache-control") == 0);

    // A notification-triggered fetch asks the CDN for fresh data, and so does its bypass retry.
    const std::size_t before = server.Requests("splitChanges").size();
    version = 2;
    h.ctx->SynchronizeFlags(2, std::nullopt, FetchTrigger::kStreaming);
    const auto all = server.Requests("splitChanges");
    CHECK(all.size() > before);
    for (std::size_t i = before; i < all.size(); ++i) {
        CHECK_EQ(all[i].header("cache-control"), std::string("no-cache"));
    }
    CHECK(h.ctx->storage().snapshot()->flag("f")->change_number == 2);
}

SPLIT_TEST(sync_polling_applies_updates_and_stops_promptly) {
    std::atomic<int> version{1};
    MockServer server([&](const Request& r) {
        const std::int64_t since = std::stoll(r.Param("since"));
        if (since == -1) return Page({MakeFlag("f", 1, {}, "v1")}, -1, 1);
        if (since == 1 && version == 2) return Page({MakeFlag("f", 2, {}, "v2")}, 1, 2);
        return Page({}, since, since);
    });
    Harness h(server);
    CHECK(h.ctx->SyncAll(true) == SyncAllResult::kSynced);
    std::thread poller([&] { h.ctx->Poll(Millis(20), Millis(20)); });
    version = 2;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    const split::core::LocalEvaluator ev;
    std::string treatment;
    while (std::chrono::steady_clock::now() < deadline) {
        treatment = ev.Evaluate(*h.ctx->storage().snapshot(), "k", std::nullopt, "f", nullptr).treatment;
        if (treatment == "v2") break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK_EQ(treatment, std::string("v2"));
    const auto stop_started = std::chrono::steady_clock::now();
    h.stop->RequestStop();
    poller.join();
    CHECK(std::chrono::steady_clock::now() - stop_started < std::chrono::seconds(1));
}

SPLIT_TEST(sync_stop_interrupts_the_initial_retry_loop) {
    MockServer server([](const Request&) { return Response{500, ""}; });
    Harness h(server);
    std::thread stopper([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        h.stop->RequestStop();
    });
    CHECK(h.ctx->SyncAll(true) == SyncAllResult::kFailed);
    stopper.join();
}

SPLIT_TEST(sync_backoff_with_jitter_stays_in_the_upper_half_of_each_wait_and_varies) {
    Backoff b(Millis(2'000), Millis(60'000), true);
    Millis wait = Millis(2'000);
    for (int i = 0; i < 12; ++i) {
        const Millis got = b.NextWait();
        CHECK(got >= wait / 2 && got <= wait);
        wait = std::min(wait * 2, Millis(60'000));
    }
    // At the cap the wait is drawn from [30 s, 60 s]; many draws must not all be equal.
    Backoff capped(Millis(60'000), Millis(60'000), true);
    Millis first = capped.NextWait();
    bool varied = false;
    for (int i = 0; i < 50; ++i) {
        const Millis got = capped.NextWait();
        CHECK(got >= Millis(30'000) && got <= Millis(60'000));
        varied = varied || got != first;
    }
    CHECK(varied);
    // A one-millisecond wait cannot be halved.
    Backoff tiny(Millis(1), Millis(1), true);
    CHECK(tiny.NextWait() == Millis(1));
}

SPLIT_TEST(sync_backoff_doubles_up_to_max) {
    Backoff b(Millis(10'000), Millis(30'000));
    CHECK(b.NextWait() == Millis(10'000));
    CHECK(b.NextWait() == Millis(20'000));
    CHECK(b.NextWait() == Millis(30'000));
    CHECK(b.NextWait() == Millis(30'000));
    b.Reset();
    CHECK(b.NextWait() == Millis(10'000));
    Backoff big(Millis(1), Millis(1'000'000));
    for (int i = 0; i < 100; ++i) big.NextWait();
    CHECK(big.NextWait() == Millis(1'000'000));
}
