#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "check.hpp"
#include "core/evaluator.hpp"
#include "core/push.hpp"
#include "mock_server.hpp"
#include "runtime/runtime.hpp"
#include "runtime/thread_start.hpp"
#include "server_config.hpp"

using namespace split::runtime;
using split::core::Json;
using split_test::MockServer;
using split_test::Request;
using split_test::Response;

namespace {

const char* kKey = "sdk-key-for-tests-1234";
const char* kJwt =
    "eyJhbGciOiJIUzI1NiJ9."
    "eyJ4LWFibHktY2FwYWJpbGl0eSI6ICJ7XCJ4eHh4X3h4eHhfc3BsaXRzXCI6IFtcInN1YnNjcmliZVwiXSwgXCJ4eHh4X3h4eHhfc2VnbWVudHNc"
    "IjogW1wic3Vic2NyaWJlXCJdLCBcImNvbnRyb2xfcHJpXCI6IFtcInN1YnNjcmliZVwiLCBcImNoYW5uZWwtbWV0YWRhdGE6cHVibGlzaGVyc1wi"
    "XSwgXCJjb250cm9sX3NlY1wiOiBbXCJzdWJzY3JpYmVcIiwgXCJjaGFubmVsLW1ldGFkYXRhOnB1Ymxpc2hlcnNcIl19IiwgImV4cCI6IDE3MDAw"
    "MDM2MDAsICJpYXQiOiAxNzAwMDAwMDAwfQ.sig";

// SSE connections served by the mock server. A message reaches the connections open when sent.
class SseHub {
public:
    Response Respond() {
        Response r;
        r.stream = [this](const split_test::Writer& write) { Serve(write); };
        return r;
    }

    void Send(const std::string& text) {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& c : conns_) c->queue.push_back(text);
        changed_.notify_all();
    }

    // Ends the open connections.
    void Close() {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& c : conns_) c->closed = true;
        changed_.notify_all();
    }

    void Shutdown() {
        std::lock_guard<std::mutex> lock(mutex_);
        down_ = true;
        changed_.notify_all();
    }

    std::size_t Connections() {
        std::lock_guard<std::mutex> lock(mutex_);
        return count_;
    }

private:
    struct Conn {
        std::deque<std::string> queue;
        bool closed = false;
    };

    void Serve(const split_test::Writer& write) {
        auto conn = std::make_shared<Conn>();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (down_) return;
            conns_.push_back(conn);
            ++count_;
        }
        while (true) {
            std::string text;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                changed_.wait(lock, [&] { return down_ || conn->closed || !conn->queue.empty(); });
                if (down_ || conn->closed) break;
                text = std::move(conn->queue.front());
                conn->queue.pop_front();
            }
            if (!write(text)) break;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        conns_.erase(std::remove(conns_.begin(), conns_.end(), conn), conns_.end());
    }

    std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<std::shared_ptr<Conn>> conns_;
    std::size_t count_ = 0;
    bool down_ = false;
};

std::string Message(const std::string& channel, const Json& inner, std::int64_t ts) {
    const Json data{{"id", "x"}, {"timestamp", ts}, {"encoding", "json"}, {"channel", channel}, {"data", inner.dump()}};
    return "event: message\ndata: " + data.dump() + "\n\n";
}

std::string MakeOccupancy(const std::string& channel, std::int64_t publishers, std::int64_t ts) {
    const Json data{{"id", "o"},
                    {"timestamp", ts},
                    {"encoding", "json"},
                    {"channel", std::string(split::core::kOccupancyPrefix) + channel},
                    {"data", Json{{"metrics", {{"publishers", publishers}}}}.dump()},
                    {"name", "[meta]occupancy"}};
    return "event: message\ndata: " + data.dump() + "\n\n";
}

std::string MakeControl(const std::string& kind, std::int64_t ts) {
    return Message("control_pri", Json{{"type", "CONTROL"}, {"controlType", kind}}, ts);
}

std::string MakeAblyError(std::int64_t code) {
    return "event: error\ndata: " +
           Json{{"message", "error"}, {"code", code}, {"statusCode", code / 100}, {"href", "h"}}.dump() + "\n\n";
}

std::string Base64(const std::string& data) {
    static const char* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (std::size_t i = 0; i < data.size(); i += 3) {
        const std::size_t len = std::min<std::size_t>(3, data.size() - i);
        std::uint32_t n = static_cast<unsigned char>(data[i]) << 16;
        if (len > 1) n |= static_cast<unsigned char>(data[i + 1]) << 8;
        if (len > 2) n |= static_cast<unsigned char>(data[i + 2]);
        for (std::size_t j = 0; j < 4; ++j) out.push_back(j <= len ? a[(n >> (18 - 6 * j)) & 63] : '=');
    }
    return out;
}

Json MakeFlag(const std::string& name, std::int64_t cn, const std::string& treatment, const std::string& segment = "") {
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
                {"sets", Json::array()},
                {"algo", 2},
                {"conditions",
                 Json::array({Json{{"conditionType", "ROLLOUT"},
                                   {"label", "rule"},
                                   {"matcherGroup", {{"combiner", "AND"}, {"matchers", Json::array({matcher})}}},
                                   {"partitions", Json::array({Json{{"treatment", treatment}, {"size", 100}}})}}})}};
}

}  // namespace

namespace {

Response Page(const std::vector<Json>& flags, std::int64_t s, std::int64_t t) {
    return {
        200,
        Json{{"ff", {{"d", flags}, {"s", s}, {"t", t}}}, {"rbs", {{"d", Json::array()}, {"s", -1}, {"t", -1}}}}.dump()};
}

Response MakeSegment(const std::vector<std::string>& added, std::int64_t since, std::int64_t till) {
    return {
        200,
        Json{{"name", "s1"}, {"added", added}, {"removed", Json::array()}, {"since", since}, {"till", till}}.dump()};
}

Response TokenOk() { return {200, Json{{"pushEnabled", true}, {"token", kJwt}}.dump()}; }

template <typename F>
bool Until(F cond, std::chrono::milliseconds limit = std::chrono::milliseconds(5000)) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (!cond()) {
        if (std::chrono::steady_clock::now() > deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return true;
}

// Keep a worker's fetch blocked until the SSE reader actually fills its queue.
// A fixed delay can expire before a sanitizer build parses the notification burst.
struct OverflowGate {
    std::mutex mutex;
    std::condition_variable changed;
    bool observed = false;
    bool released = false;
    std::size_t processed = 0;
    std::size_t parse_errors = 0;

    bool WaitForOverflow() {
        std::unique_lock<std::mutex> lock(mutex);
        return changed.wait_for(lock, std::chrono::seconds(90), [&] { return observed; });
    }

    Logger logger() {
        return Logger([this](LogLevel, const std::string& text) {
            std::lock_guard<std::mutex> lock(mutex);
            if (text.find("Processing feature flag update") == 0 || text.find("Processing segment_update:") == 0) {
                ++processed;
            }
            if (text.find("error parsing event") == 0) ++parse_errors;
            if (text.find("Streaming work queue full") != std::string::npos) {
                observed = true;
                changed.notify_all();
            }
        });
    }

    std::string status() {
        std::lock_guard<std::mutex> lock(mutex);
        if (observed) return "overflow observed";
        return "no overflow; processed=" + std::to_string(processed) +
               "; parse_errors=" + std::to_string(parse_errors) + "; released=" + std::to_string(released);
    }

    Response Hold(Response response) {
        response.stream = [this, body = std::move(response.body)](const split_test::Writer& write) {
            std::unique_lock<std::mutex> lock(mutex);
            changed.wait_for(lock, std::chrono::seconds(120), [&] { return observed; });
            released = true;
            lock.unlock();
            write(body);
        };
        return response;
    }
};

// Auth answers `auth`; flag f (treatment v1, change number 1) is the initial data. Routes added
// with `route` answer "<path>?since=<since>" and win over the defaults.
struct Env {
    // Test hooks that can throw, to see how the background threads cope.
    struct Hooks {
        EventSink sink;
        std::function<void(const PushTelemetry&)> on_telemetry;
    };

    SseHub hub;
    std::mutex mutex;
    Response auth;
    std::map<std::string, Response> routes;
    Hooks hooks;
    std::vector<PushTelemetry> telemetry;
    MockServer server;
    std::unique_ptr<Runtime> rt;

    explicit Env(Response auth_response, const std::function<void(RuntimeConfig&, SyncTimings&)>& tune = {},
                 std::map<std::string, Response> initial_routes = {}, Hooks test_hooks = {})
        : auth(std::move(auth_response)),
          routes(std::move(initial_routes)),
          hooks(std::move(test_hooks)),
          server([this](const Request& r) { return Handle(r); }) {
        RuntimeConfig c = ServerRuntimeConfig(kKey);
        c.urls = ServiceUrls::FromSplitProxy(server.Url());
        c.urls.streaming = server.Url();
        c.machine_ip = "10.1.2.3";
        c.machine_name = "test-host";
        c.features_refresh_rate = Millis(100);
        c.segments_refresh_rate = Millis(3'600'000);
        c.metrics_refresh_rate = Millis(3'600'000);
        c.flush_timeout = Millis(500);
        SyncTimings t;
        t.on_demand_base = Millis(1);
        t.flags_on_demand_max = Millis(2);
        t.segments_on_demand_max = Millis(2);
        t.on_demand_retries = 3;
        t.sync_all_base = Millis(10);
        t.sync_all_max = Millis(20);
        t.push_backoff_base = Millis(50);
        t.push_backoff_max = Millis(100);
        t.sse_idle_timeout = Millis(10'000);
        t.token_refresh_grace = Millis(600'000);
        t.token_refresh_min = Millis(1);
        if (tune) tune(c, t);
        rt = std::make_unique<Runtime>(std::move(c), hooks.sink, t);
        rt->OnPushTelemetry([this](const PushTelemetry& e) {
            if (hooks.on_telemetry) hooks.on_telemetry(e);
            std::lock_guard<std::mutex> lock(mutex);
            telemetry.push_back(e);
        });
        rt->Start();
    }

    ~Env() {
        rt->stop();
        hub.Shutdown();
    }

    Response Handle(const Request& r) {
        if (r.path == "/event-stream") return hub.Respond();
        std::lock_guard<std::mutex> lock(mutex);
        if (r.path == "/api/v2/auth") return auth;
        const auto it = routes.find(r.path + "?since=" + r.Param("since"));
        if (it != routes.end()) return it->second;
        if (r.path == "/api/splitChanges") {
            if (r.Param("since") == "-1") return Page({MakeFlag("f", 1, "v1")}, -1, 1);
            const auto since = std::stoll(r.Param("since"));
            return Page({}, since, since);
        }
        return {404, ""};
    }

    void Route(const std::string& key, Response response) {
        std::lock_guard<std::mutex> lock(mutex);
        routes[key] = std::move(response);
    }

    std::size_t Requests(const std::string& suffix) const { return server.Requests(suffix).size(); }

    bool FetchedWith(const std::string& query_part) const {
        for (const auto& r : server.Requests("/splitChanges")) {
            if (r.raw_query.find(query_part) != std::string::npos) return true;
        }
        return false;
    }

    std::string Treatment(const std::string& name) const {
        return split::core::LocalEvaluator().Evaluate(*rt->snapshot(), "k", std::nullopt, name, nullptr).treatment;
    }

    SyncMode Mode() const { return rt->status().mode; }

    std::vector<std::int64_t> StreamingEvents(StreamingEventType type) {
        std::lock_guard<std::mutex> lock(mutex);
        std::vector<std::int64_t> out;
        for (const auto& e : telemetry) {
            if (e.kind == PushTelemetry::Kind::kStreaming && e.type == type) out.push_back(e.data);
        }
        return out;
    }

    std::size_t Count(PushTelemetry::Kind kind, UpdateFromSse update = UpdateFromSse::kSplit) {
        std::lock_guard<std::mutex> lock(mutex);
        return static_cast<std::size_t>(std::count_if(telemetry.begin(), telemetry.end(), [&](const PushTelemetry& e) {
            return e.kind == kind && (kind != PushTelemetry::Kind::kUpdateFromSse || e.update == update);
        }));
    }

    // Waits for connection n and sends occupancy so streaming comes up.
    bool Connect(std::size_t n) {
        if (!Until([&] { return hub.Connections() >= n; })) return false;
        hub.Send(MakeOccupancy("control_pri", 2, 1));
        return Until([&] { return Mode() == SyncMode::kStreaming; });
    }
};

}  // namespace

SPLIT_TEST(push_streaming_up_stops_polling_and_applies_instant_updates) {
    Env env(TokenOk());
    CHECK(Until([&] { return env.hub.Connections() == 1; }));
    CHECK(env.Mode() != SyncMode::kStreaming);
    const auto streams = env.server.Requests("/event-stream");
    CHECK_EQ(streams.size(), 1u);
    if (!streams.empty()) {
        const auto& s = streams[0];
        CHECK_EQ(s.Param("v"), "1.1");
        CHECK_EQ(s.Param("accessToken"), kJwt);
        CHECK_EQ(s.Param("channels"),
                 "xxxx_xxxx_segments,xxxx_xxxx_splits,[?occupancy=metrics.publishers]control_pri,"
                 "[?occupancy=metrics.publishers]control_sec");
        CHECK_EQ(s.header("accept"), "text/event-stream");
        CHECK_EQ(s.header("splitsdkclientkey"), "1234");
        CHECK(s.header("splitsdkversion").rfind("cpp_", 0) == 0);
        CHECK_EQ(s.header("splitsdkmachineip"), "10.1.2.3");
    }
    const auto auth = env.server.Requests("/api/v2/auth");
    CHECK(!auth.empty() && auth[0].raw_query == "s=1.3");
    if (!auth.empty()) CHECK_EQ(auth[0].header("authorization"), std::string("Bearer ") + kKey);

    CHECK(env.Connect(1));
    const auto settled = env.Requests("/splitChanges");
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    CHECK_EQ(env.Requests("/splitChanges"), settled);

    const std::string payload = Base64(MakeFlag("f2", 2, "on").dump());
    env.hub.Send(Message("xxxx_xxxx_splits",
                         Json{{"type", "SPLIT_UPDATE"}, {"changeNumber", 2}, {"pcn", 1}, {"c", 0}, {"d", payload}}, 2));
    CHECK(Until([&] { return env.Treatment("f2") == "on"; }));
    CHECK_EQ(env.rt->snapshot()->flag_change_number(), 2);
    CHECK_EQ(env.Requests("/splitChanges"), settled);
    CHECK_EQ(env.Count(PushTelemetry::Kind::kUpdateFromSse), 1u);
    CHECK((env.StreamingEvents(StreamingEventType::kConnectionEstablished) == std::vector<std::int64_t>{0}));
    CHECK((env.StreamingEvents(StreamingEventType::kSyncModeUpdate) ==
           std::vector<std::int64_t>{event_data::kSyncModeStreaming}));
    CHECK((env.StreamingEvents(StreamingEventType::kTokenRefresh) == std::vector<std::int64_t>{1700003600LL * 1000}));
    CHECK(env.rt->stop());
}

SPLIT_TEST(push_updates_without_payload_fetch_and_kill_and_segment_updates_apply) {
    Env env(TokenOk());
    CHECK(env.Connect(1));
    CHECK_EQ(env.Treatment("f"), "v1");
    env.Route("/api/splitChanges?since=1", Page({MakeFlag("f", 3, "v3")}, 1, 3));
    env.Route("/api/segmentChanges/s1?since=-1", MakeSegment({"k"}, -1, 7));
    env.Route("/api/segmentChanges/s1?since=7", MakeSegment({}, 7, 7));

    env.hub.Send(Message("xxxx_xxxx_splits", Json{{"type", "SPLIT_UPDATE"}, {"changeNumber", 3}}, 2));
    CHECK(Until([&] { return env.Treatment("f") == "v3"; }));

    env.hub.Send(Message(
        "xxxx_xxxx_splits",
        Json{{"type", "SPLIT_KILL"}, {"changeNumber", 4}, {"splitName", "f"}, {"defaultTreatment", "killed"}}, 3));
    CHECK(Until([&] { return env.Treatment("f") == "killed"; }));
    CHECK(Until([&] { return env.FetchedWith("till=3"); }));

    env.hub.Send(
        Message("xxxx_xxxx_segments", Json{{"type", "SEGMENT_UPDATE"}, {"changeNumber", 7}, {"segmentName", "s1"}}, 4));
    CHECK(Until([&] { return env.rt->snapshot()->SegmentChangeNumber("s1") == std::optional<std::int64_t>(7); }));
}

namespace {

// A definition that cannot be parsed: the required "seed" is missing.
Json MalformedFlag(const std::string& name, std::int64_t cn) {
    Json flag = MakeFlag(name, cn, "bad");
    flag.erase("seed");
    return flag;
}

Json RuleBasedSegmentDefinition(std::int64_t cn, bool malformed) {
    Json rbs{{"name", "r1"},
             {"trafficTypeName", "user"},
             {"changeNumber", cn},
             {"status", "ACTIVE"},
             {"excluded", {{"keys", Json::array()}, {"segments", Json::array()}}},
             {"conditions",
              Json::array({Json{{"conditionType", "WHITELIST"},
                                {"label", "r"},
                                {"matcherGroup",
                                 {{"combiner", "AND"},
                                  {"matchers", Json::array({Json{{"matcherType", "ALL_KEYS"}, {"negate", false}}})}}},
                                {"partitions", Json::array()}}})}};
    if (malformed) rbs.erase("trafficTypeName");
    return rbs;
}

}  // namespace

// A flag whose newer definition cannot be parsed is not served from its older definition: the change
// number advances, so it is never refetched, and the flag reads as not found (control).
SPLIT_TEST(push_flag_that_fails_to_parse_stops_serving_its_old_definition) {
    std::vector<std::string> logs;
    std::mutex log_mutex;
    Env env(TokenOk(), [&](RuntimeConfig& c, SyncTimings&) {
        c.logger = Logger([&](LogLevel, const std::string& m) {
            std::lock_guard<std::mutex> lock(log_mutex);
            logs.push_back(m);
        });
    });
    CHECK(env.Connect(1));
    CHECK_EQ(env.Treatment("f"), "v1");
    env.Route("/api/splitChanges?since=1", Page({MalformedFlag("f", 3)}, 1, 3));
    env.hub.Send(Message("xxxx_xxxx_splits", Json{{"type", "SPLIT_UPDATE"}, {"changeNumber", 3}}, 2));
    CHECK(Until([&] { return env.rt->snapshot()->flag_change_number() == 3; }));
    CHECK_EQ(env.Treatment("f"), "control");
    std::lock_guard<std::mutex> lock(log_mutex);
    bool warned = false;
    for (const auto& m : logs)
        warned |= m.find("\"f\"") != std::string::npos && m.find("could not be parsed") != std::string::npos;
    CHECK(warned);
}

// Same for an instant update whose payload cannot be parsed (it falls back to a fetch).
SPLIT_TEST(push_instant_update_that_fails_to_parse_stops_serving_the_old_definition) {
    Env env(TokenOk());
    CHECK(env.Connect(1));
    CHECK_EQ(env.Treatment("f"), "v1");
    env.Route("/api/splitChanges?since=1", Page({MalformedFlag("f", 2)}, 1, 2));
    env.hub.Send(Message("xxxx_xxxx_splits",
                         Json{{"type", "SPLIT_UPDATE"},
                              {"changeNumber", 2},
                              {"pcn", 1},
                              {"c", 0},
                              {"d", Base64(MalformedFlag("f", 2).dump())}},
                         2));
    CHECK(Until([&] { return env.rt->snapshot()->flag_change_number() == 2; }));
    CHECK_EQ(env.Treatment("f"), "control");
}

// A rule-based segment that fails to parse is dropped rather than kept at its older definition.
SPLIT_TEST(push_rule_based_segment_that_fails_to_parse_is_dropped) {
    Env env(TokenOk());
    CHECK(env.Connect(1));
    env.hub.Send(Message("xxxx_xxxx_splits",
                         Json{{"type", "RB_SEGMENT_UPDATE"},
                              {"changeNumber", 5},
                              {"pcn", -1},
                              {"c", 0},
                              {"d", Base64(RuleBasedSegmentDefinition(5, false).dump())}},
                         2));
    CHECK(Until([&] { return env.rt->snapshot()->RuleBasedSegmentChangeNumber() == 5; }));
    CHECK(env.rt->snapshot()->rule_based_segment("r1") != nullptr);
    env.Route(
        "/api/splitChanges?since=1",
        Response{200, Json{{"ff", {{"d", Json::array()}, {"s", 1}, {"t", 1}}},
                           {"rbs", {{"d", Json::array({RuleBasedSegmentDefinition(6, true)})}, {"s", 5}, {"t", 6}}}}
                          .dump()});
    env.hub.Send(Message("xxxx_xxxx_splits",
                         Json{{"type", "RB_SEGMENT_UPDATE"},
                              {"changeNumber", 6},
                              {"pcn", 5},
                              {"c", 0},
                              {"d", Base64(RuleBasedSegmentDefinition(6, true).dump())}},
                         3));
    CHECK(Until([&] { return env.rt->snapshot()->RuleBasedSegmentChangeNumber() == 6; }));
    CHECK(env.rt->snapshot()->rule_based_segment("r1") == nullptr);
}

// A flag that refers to a rule-based segment which was dropped because its new definition cannot be parsed: the
// segment no longer exists, and the evaluator treats a missing rule-based segment as an exception (as the Python SDK
// does; see evaluator_missing_rule_based_segment_is_an_exception), so the flag reads as control. It does not keep
// serving what the old segment definition gave.
SPLIT_TEST(push_flag_referring_to_a_dropped_rule_based_segment_reads_as_control) {
    Env env(TokenOk());
    CHECK(env.Connect(1));
    env.hub.Send(Message("xxxx_xxxx_splits",
                         Json{{"type", "RB_SEGMENT_UPDATE"},
                              {"changeNumber", 5},
                              {"pcn", -1},
                              {"c", 0},
                              {"d", Base64(RuleBasedSegmentDefinition(5, false).dump())}},
                         2));
    CHECK(Until([&] { return env.rt->snapshot()->RuleBasedSegmentChangeNumber() == 5; }));
    Json f2 = MakeFlag("f2", 20, "in-rbs");
    f2["conditions"][0]["matcherGroup"]["matchers"][0] =
        Json{{"matcherType", "IN_RULE_BASED_SEGMENT"},
             {"negate", false},
             {"userDefinedSegmentMatcherData", {{"segmentName", "r1"}}}};
    env.hub.Send(Message(
        "xxxx_xxxx_splits",
        Json{{"type", "SPLIT_UPDATE"}, {"changeNumber", 20}, {"pcn", 1}, {"c", 0}, {"d", Base64(f2.dump())}}, 3));
    CHECK(Until([&] { return env.Treatment("f2") == "in-rbs"; }));
    env.Route(
        "/api/splitChanges?since=20",
        Response{200, Json{{"ff", {{"d", Json::array()}, {"s", 20}, {"t", 20}}},
                           {"rbs", {{"d", Json::array({RuleBasedSegmentDefinition(6, true)})}, {"s", 5}, {"t", 6}}}}
                          .dump()});
    env.hub.Send(Message("xxxx_xxxx_splits",
                         Json{{"type", "RB_SEGMENT_UPDATE"},
                              {"changeNumber", 6},
                              {"pcn", 5},
                              {"c", 0},
                              {"d", Base64(RuleBasedSegmentDefinition(6, true).dump())}},
                         4));
    CHECK(Until([&] { return env.rt->snapshot()->RuleBasedSegmentChangeNumber() == 6; }));
    CHECK(env.rt->snapshot()->rule_based_segment("r1") == nullptr);
    CHECK_EQ(env.Treatment("f2"), "control");
}

SPLIT_TEST(push_instant_updates_fetch_missing_segments_and_mismatches_fetch) {
    Env env(TokenOk());
    env.Route("/api/segmentChanges/s1?since=-1", MakeSegment({"k"}, -1, 7));
    env.Route("/api/segmentChanges/s1?since=7", MakeSegment({}, 7, 7));
    CHECK(env.Connect(1));

    env.hub.Send(Message("xxxx_xxxx_splits",
                         Json{{"type", "SPLIT_UPDATE"},
                              {"changeNumber", 2},
                              {"pcn", 1},
                              {"c", 0},
                              {"d", Base64(MakeFlag("f2", 2, "in-segment", "s1").dump())}},
                         2));
    CHECK(Until([&] { return env.Treatment("f2") == "in-segment"; }));
    CHECK(env.rt->snapshot()->SegmentChangeNumber("s1") == std::optional<std::int64_t>(7));

    const Json rbs{
        {"name", "r1"},
        {"trafficTypeName", "user"},
        {"changeNumber", 5},
        {"status", "ACTIVE"},
        {"excluded", {{"keys", Json::array()}, {"segments", Json::array()}}},
        {"conditions",
         Json::array({Json{
             {"conditionType", "WHITELIST"},
             {"label", "r"},
             {"matcherGroup",
              {{"combiner", "AND"}, {"matchers", Json::array({Json{{"matcherType", "ALL_KEYS"}, {"negate", false}}})}}},
             {"partitions", Json::array()}}})}};
    env.hub.Send(Message(
        "xxxx_xxxx_splits",
        Json{{"type", "RB_SEGMENT_UPDATE"}, {"changeNumber", 5}, {"pcn", -1}, {"c", 0}, {"d", Base64(rbs.dump())}}, 3));
    CHECK(Until([&] { return env.rt->snapshot()->RuleBasedSegmentChangeNumber() == 5; }));
    CHECK_EQ(env.Count(PushTelemetry::Kind::kUpdateFromSse, UpdateFromSse::kRuleBasedSegment), 1u);

    env.hub.Send(Message("xxxx_xxxx_splits",
                         Json{{"type", "SPLIT_UPDATE"},
                              {"changeNumber", 9},
                              {"pcn", 8},
                              {"c", 0},
                              {"d", Base64(MakeFlag("f", 9, "from-payload").dump())}},
                         4));
    CHECK(Until([&] { return env.FetchedWith("since=2&rbSince=-1&till=2"); }));
    CHECK_EQ(env.Treatment("f"), "v1");
}

// A missing rule-based segment is fetched once; the flag change number is not a target for it.
SPLIT_TEST(push_instant_update_fetches_missing_rule_based_segment_without_flag_target) {
    std::vector<std::string> logs;
    std::mutex log_mutex;
    Env env(TokenOk(), [&](RuntimeConfig& c, SyncTimings&) {
        c.logger = Logger([&](LogLevel, const std::string& m) {
            std::lock_guard<std::mutex> lock(log_mutex);
            logs.push_back(m);
        });
    });
    CHECK(env.Connect(1));
    const Json rbs{
        {"name", "r1"},
        {"trafficTypeName", "user"},
        {"changeNumber", 5},
        {"status", "ACTIVE"},
        {"excluded", {{"keys", Json::array()}, {"segments", Json::array()}}},
        {"conditions",
         Json::array({Json{
             {"conditionType", "WHITELIST"},
             {"label", "r"},
             {"matcherGroup",
              {{"combiner", "AND"}, {"matchers", Json::array({Json{{"matcherType", "ALL_KEYS"}, {"negate", false}}})}}},
             {"partitions", Json::array()}}})}};
    env.Route("/api/splitChanges?since=20", Response{200, Json{{"ff", {{"d", Json::array()}, {"s", 20}, {"t", 20}}},
                                                               {"rbs", {{"d", Json::array({rbs})}, {"s", 5}, {"t", 5}}}}
                                                              .dump()});
    Json f2 = MakeFlag("f2", 20, "in-rbs");
    f2["conditions"][0]["matcherGroup"]["matchers"][0] =
        Json{{"matcherType", "IN_RULE_BASED_SEGMENT"},
             {"negate", false},
             {"userDefinedSegmentMatcherData", {{"segmentName", "r1"}}}};
    const auto before = env.Requests("/splitChanges");
    env.hub.Send(Message(
        "xxxx_xxxx_splits",
        Json{{"type", "SPLIT_UPDATE"}, {"changeNumber", 20}, {"pcn", 1}, {"c", 0}, {"d", Base64(f2.dump())}}, 2));
    CHECK(Until([&] { return env.Treatment("f2") == "in-rbs"; }));
    CHECK(env.rt->snapshot()->rule_based_segment("r1") != nullptr);
    // Later flag work is not held behind retries.
    env.Route("/api/splitChanges?since=20", Page({MakeFlag("f", 21, "v21")}, 20, 21));
    env.hub.Send(Message("xxxx_xxxx_splits", Json{{"type", "SPLIT_UPDATE"}, {"changeNumber", 21}}, 3));
    CHECK(Until([&] { return env.Treatment("f") == "v21"; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    // One fetch for the segment, two pages for change number 21.
    CHECK_EQ(env.Requests("/splitChanges"), before + 3);
    for (const auto& r : env.server.Requests("/splitChanges")) CHECK(!r.HasParam("till"));
    std::lock_guard<std::mutex> lock(log_mutex);
    for (const auto& m : logs) CHECK(m.find("No changes fetched") == std::string::npos);
}

// A failed initial sync leaves the SDK not ready, but streaming still starts and its full sync
// makes the SDK ready.
SPLIT_TEST(push_failed_initial_sync_becomes_ready_when_streaming_syncs) {
    Env env(TokenOk(), [](RuntimeConfig& c, SyncTimings&) { c.retry_enabled = false; },
            {{"/api/splitChanges?since=-1", Response{500, ""}}});
    CHECK(Until([&] { return env.hub.Connections() == 1; }));
    CHECK(!env.rt->IsReady());
    CHECK_EQ(env.Requests("/splitChanges"), 1u);
    env.Route("/api/splitChanges?since=-1", Page({MakeFlag("f", 1, "v1")}, -1, 1));
    CHECK(env.Connect(1));
    CHECK(env.rt->BlockUntilReady(Millis(5000)));
    CHECK_EQ(env.Treatment("f"), "v1");
}

SPLIT_TEST(push_occupancy_and_control_switch_between_streaming_and_polling) {
    Env env(TokenOk());
    CHECK(env.Connect(1));
    env.hub.Send(MakeOccupancy("control_pri", 0, 10));
    env.hub.Send(MakeOccupancy("control_sec", 0, 11));
    CHECK(Until([&] { return env.Mode() == SyncMode::kPolling; }));
    const auto before = env.Requests("/splitChanges");
    std::this_thread::sleep_for(std::chrono::milliseconds(350));
    CHECK(env.Requests("/splitChanges") >= before + 2);

    env.hub.Send(MakeOccupancy("control_sec", 1, 12));
    CHECK(Until([&] { return env.Mode() == SyncMode::kStreaming; }));
    env.hub.Send(MakeControl("STREAMING_PAUSED", 13));
    CHECK(Until([&] { return env.Mode() == SyncMode::kPolling; }));
    env.hub.Send(MakeControl("STREAMING_RESUMED", 14));
    CHECK(Until([&] { return env.Mode() == SyncMode::kStreaming; }));
    env.hub.Send(MakeControl("STREAMING_DISABLED", 15));
    CHECK(Until([&] { return env.Mode() == SyncMode::kPolling; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK_EQ(env.hub.Connections(), 1u);
    CHECK_EQ(env.Requests("/v2/auth"), 1u);
    using namespace event_data;
    CHECK((env.StreamingEvents(StreamingEventType::kStreamingStatus) ==
           std::vector<std::int64_t>{kStreamingPaused, kStreamingEnabled, kStreamingPaused, kStreamingEnabled,
                                     kStreamingDisabled}));
    CHECK((env.StreamingEvents(StreamingEventType::kOccupancySec) == std::vector<std::int64_t>{0, 1}));
}

// Only the fetch that a notification triggers asks the CDN for fresh data; the initial sync, the polls
// and the catch-up after streaming comes up do not.
SPLIT_TEST(push_cache_control_is_sent_only_on_notification_triggered_flag_fetches) {
    Env env(TokenOk());
    env.Route("/api/splitChanges?since=1", Page({MakeFlag("f", 3, "v3")}, 1, 3));
    CHECK(env.Connect(1));
    const auto before = env.server.Requests("/splitChanges");
    CHECK(!before.empty());
    for (const auto& r : before) CHECK(r.headers.count("cache-control") == 0);

    env.hub.Send(Message("xxxx_xxxx_splits", Json{{"type", "SPLIT_UPDATE"}, {"changeNumber", 3}}, 2));
    CHECK(Until([&] { return env.Treatment("f") == "v3"; }));
    CHECK(Until([&] { return env.server.Requests("/splitChanges").size() > before.size(); }));
    const auto all = env.server.Requests("/splitChanges");
    for (std::size_t i = before.size(); i < all.size(); ++i) {
        CHECK_EQ(all[i].header("cache-control"), std::string("no-cache"));
    }
}

// STREAMING_RESET (Dart `ControlReset`): drop the connection, fall back to polling, authenticate again and
// reconnect. It is a control message, not a parse error.
SPLIT_TEST(push_streaming_reset_reauthenticates_and_reconnects) {
    Env env(TokenOk());
    CHECK(env.Connect(1));
    CHECK_EQ(env.Requests("/v2/auth"), 1u);
    env.hub.Send(MakeControl("STREAMING_RESET", 5));
    CHECK(Until([&] { return env.Mode() == SyncMode::kPolling; }));
    CHECK(Until([&] { return env.hub.Connections() == 2; }));
    CHECK_EQ(env.Requests("/v2/auth"), 2u);
    CHECK(env.Connect(2));
    const auto auth = env.server.Requests("/api/v2/auth");
    CHECK_EQ(auth.size(), 2u);
    for (const auto& a : auth) CHECK_EQ(a.raw_query, std::string("s=1.3"));
    // The reset is not a connection error: the stream reconnects once and stays up.
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK_EQ(env.hub.Connections(), 2u);
    CHECK(env.Mode() == SyncMode::kStreaming);
    // A reset on the new connection restarts the flow again.
    env.hub.Send(MakeControl("STREAMING_RESET", 6));
    CHECK(Until([&] { return env.hub.Connections() == 3; }));
    CHECK(env.Connect(3));
    CHECK_EQ(env.Requests("/v2/auth"), 3u);
}

SPLIT_TEST(push_retryable_errors_and_disconnects_reconnect) {
    Env env(TokenOk());
    CHECK(env.Connect(1));
    env.hub.Send(MakeAblyError(40142));
    CHECK(Until([&] { return env.hub.Connections() == 2; }));
    CHECK_EQ(env.Requests("/v2/auth"), 2u);
    CHECK(env.Connect(2));

    env.hub.Close();
    CHECK(Until([&] { return env.Mode() == SyncMode::kPolling; }));
    CHECK(env.Connect(3));
    CHECK((env.StreamingEvents(StreamingEventType::kAblyError) == std::vector<std::int64_t>{40142}));
    const auto errors = env.StreamingEvents(StreamingEventType::kSseConnectionError);
    CHECK(std::find(errors.begin(), errors.end(), event_data::kConnectionNonRequested) != errors.end());

    env.hub.Send(MakeAblyError(40300));
    CHECK(Until([&] { return env.Mode() == SyncMode::kPolling; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK_EQ(env.hub.Connections(), 3u);
}

SPLIT_TEST(push_idle_connections_are_restarted_and_keepalives_count_as_traffic) {
    Env env(TokenOk(), [](RuntimeConfig&, SyncTimings& t) { t.sse_idle_timeout = Millis(1500); });
    CHECK(env.Connect(1));
    for (int i = 0; i < 25; ++i) {
        env.hub.Send(":keepalive\n\n");
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    CHECK_EQ(env.hub.Connections(), 1u);
    CHECK(Until([&] { return env.hub.Connections() == 2; }));
}

SPLIT_TEST(push_token_is_refreshed_before_it_expires) {
    Env env(TokenOk(), [](RuntimeConfig&, SyncTimings& t) { t.token_refresh_grace = Millis(3'599'700); });
    CHECK(env.Connect(1));
    CHECK(Until([&] { return env.hub.Connections() >= 2; }));
    CHECK(env.Requests("/v2/auth") >= 2);
    const auto errors = env.StreamingEvents(StreamingEventType::kSseConnectionError);
    CHECK(std::find(errors.begin(), errors.end(), event_data::kConnectionRequested) != errors.end());
    const auto modes = env.StreamingEvents(StreamingEventType::kSyncModeUpdate);
    CHECK(std::find(modes.begin(), modes.end(), event_data::kSyncModePolling) == modes.end());
}

SPLIT_TEST(push_disabled_falls_back_to_polling_for_good) {
    Env env(Response{200, Json{{"pushEnabled", false}, {"token", ""}}.dump()});
    CHECK(Until([&] { return env.Mode() == SyncMode::kPolling; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK_EQ(env.hub.Connections(), 0u);
    CHECK_EQ(env.Requests("/v2/auth"), 1u);
    CHECK(env.Requests("/splitChanges") >= 3);
}

// When neither the streaming connection thread nor the polling thread can be started, the supervisor thread polls
// itself: reporting the polling mode while nothing synchronizes would be false.
SPLIT_TEST(push_polls_on_the_supervisor_thread_when_no_thread_can_be_started_for_streaming_or_polling) {
    struct Restore {
        ~Restore() {
            ThreadStartSkips() = 0;
            ThreadStartFailures() = 0;
        }
    } restore;
    ThreadStartSkips() = 3;  // the three push workers start; the connection and polling threads do not
    ThreadStartFailures() = 1000;
    Env env(TokenOk());
    CHECK(Until([&] { return env.Mode() == SyncMode::kPolling; }));
    const std::size_t settled = env.Requests("/splitChanges");
    CHECK(Until([&] { return env.Requests("/splitChanges") >= settled + 3; }));
    CHECK_EQ(env.hub.Connections(), 0u);
}

// A 4xx from /v2/auth (the SDK key is rejected) is not retried: streaming stays off and polling goes on.
SPLIT_TEST(push_auth_client_errors_are_not_retried_and_polling_continues) {
    for (const int status : {400, 401, 403, 404}) {
        Env env(Response{status, ""});
        CHECK(Until([&] { return env.Mode() == SyncMode::kPolling; }));
        CHECK(Until([&] { return env.Count(PushTelemetry::Kind::kAuthRejection) >= 1; }));
        std::this_thread::sleep_for(std::chrono::milliseconds(500));  // many backoff periods
        CHECK_EQ(env.Requests("/v2/auth"), 1u);
        CHECK_EQ(env.Count(PushTelemetry::Kind::kAuthRejection), 1u);
        CHECK_EQ(env.hub.Connections(), 0u);
        CHECK(env.Mode() == SyncMode::kPolling);
        CHECK(env.Requests("/splitChanges") >= 3);  // polling keeps going at the normal rate
    }
}

static void SetRecoveryInterval(RuntimeConfig& c, SyncTimings&) { c.auth_recovery_interval = Millis(250); }

// After a rejected key, one fresh authentication per interval; a restored key brings streaming back.
SPLIT_TEST(push_auth_rejection_recovers_when_the_key_is_accepted_again) {
    for (const int status : {400, 401, 403, 404}) {
        Env env(Response{status, ""}, SetRecoveryInterval);
        CHECK(Until([&] { return env.Count(PushTelemetry::Kind::kAuthRejection) >= 1; }));
        CHECK(env.Mode() == SyncMode::kPolling);
        {
            std::lock_guard<std::mutex> lock(env.mutex);
            env.auth = TokenOk();
        }
        CHECK(env.Connect(1));
        CHECK(Until([&] { return env.Mode() == SyncMode::kStreaming; }));
        CHECK(env.Requests("/v2/auth") >= 2);
    }
}

// A key that stays rejected is tried once per interval, not more, and polling goes on.
SPLIT_TEST(push_auth_rejection_retries_once_per_interval) {
    Env env(Response{401, ""}, SetRecoveryInterval);
    CHECK(Until([&] { return env.Requests("/v2/auth") >= 1; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(800));
    const auto attempts = env.Requests("/v2/auth");
    CHECK(attempts >= 2);
    CHECK(attempts <= 5);  // about 1 + 800/250; never a retry storm
    CHECK_EQ(env.hub.Connections(), 0u);
    CHECK(env.Mode() == SyncMode::kPolling);
    CHECK(env.Requests("/splitChanges") >= 3);
}

SPLIT_TEST(push_destroy_interrupts_the_auth_recovery_wait) {
    auto env = std::make_unique<Env>(
        Response{401, ""}, [](RuntimeConfig& c, SyncTimings&) { c.auth_recovery_interval = Millis(3'600'000); });
    CHECK(Until([&] { return env->Count(PushTelemetry::Kind::kAuthRejection) >= 1; }));
    const auto started = std::chrono::steady_clock::now();
    env->rt->stop();
    CHECK(std::chrono::steady_clock::now() - started < std::chrono::milliseconds(2500));
}

// pushEnabled=false is a decision of the service, not a rejection: no further authentication.
SPLIT_TEST(push_disabled_by_the_service_is_never_authenticated_again) {
    Env env(Response{200, Json{{"pushEnabled", false}, {"token", ""}}.dump()}, SetRecoveryInterval);
    CHECK(Until([&] { return env.Mode() == SyncMode::kPolling; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(800));
    CHECK_EQ(env.Requests("/v2/auth"), 1u);
}

// Transient auth failures (408, 429, 5xx) keep the backoff and retry.
SPLIT_TEST(push_auth_transient_errors_are_retried) {
    for (const int status : {408, 429, 500, 503}) {
        Env env(Response{status, ""});
        CHECK(Until([&] { return env.Mode() == SyncMode::kPolling; }));
        CHECK(Until([&] { return env.Requests("/v2/auth") >= 3; }));
        CHECK(Until([&] { return env.Count(PushTelemetry::Kind::kAuthRejection) >= (status < 500 ? 3u : 0u); }));
        CHECK_EQ(env.hub.Connections(), 0u);
    }
}

SPLIT_TEST(push_streaming_disabled_in_config_only_polls) {
    Env env(TokenOk(), [](RuntimeConfig& c, SyncTimings&) { c.streaming_enabled = false; });
    CHECK(Until([&] { return env.Mode() == SyncMode::kPolling; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    CHECK_EQ(env.Requests("/v2/auth"), 0u);
}

SPLIT_TEST(push_stop_ends_an_open_stream_promptly) {
    Env env(TokenOk());
    CHECK(env.Connect(1));
    const auto started = std::chrono::steady_clock::now();
    env.rt->stop();
    CHECK(std::chrono::steady_clock::now() - started < std::chrono::milliseconds(2500));
}

SPLIT_TEST(push_queue_overflow_reconnects_and_resynchronizes) {
    OverflowGate gate;
    Env env(TokenOk(), [&](RuntimeConfig& c, SyncTimings&) {
        c.logger = gate.logger();
        c.read_timeout = Millis(150'000);  // Keep the held fetch alive while sanitizers parse the burst.
    });
    CHECK(env.Connect(1));
    env.Route("/api/splitChanges?since=1", gate.Hold(Page({MakeFlag("f", 2, "v2")}, 1, 2)));
    const auto update = Message("xxxx_xxxx_splits", Json{{"type", "SPLIT_UPDATE"}, {"changeNumber", 2}}, 2);
    const auto before = env.Requests("/splitChanges");
    env.hub.Send(update);
    CHECK(Until([&] { return env.Requests("/splitChanges") > before; }));
    std::string burst;
    for (int i = 0; i < 1100; ++i) burst += update;
    env.hub.Send(burst);
    CHECK(gate.WaitForOverflow());
    CHECK(Until([&] { return env.hub.Connections() >= 2; }, std::chrono::seconds(20)));
    CHECK_EQ(gate.status(), "overflow observed");
    CHECK_EQ(env.Treatment("f"), "v2");
    const auto modes = env.StreamingEvents(StreamingEventType::kSyncModeUpdate);
    CHECK(std::find(modes.begin(), modes.end(), event_data::kSyncModePolling) != modes.end());
}

SPLIT_TEST(push_keeps_notifications_during_streaming_transition) {
    Env env(TokenOk(), [](RuntimeConfig& c, SyncTimings&) { c.features_refresh_rate = Millis(3'600'000); });
    CHECK(Until([&] { return env.hub.Connections() == 1; }));
    auto delayed = Page({}, 1, 1);
    delayed.delay_ms = 1000;
    env.Route("/api/splitChanges?since=1", std::move(delayed));
    const auto before = env.Requests("/splitChanges");
    env.hub.Send(MakeOccupancy("control_pri", 2, 1));
    CHECK(Until([&] { return env.Requests("/splitChanges") > before; }));
    env.Route("/api/splitChanges?since=1", Page({MakeFlag("f", 2, "v2")}, 1, 2));
    env.hub.Send(Message("xxxx_xxxx_splits", Json{{"type", "SPLIT_UPDATE"}, {"changeNumber", 2}}, 2));
    CHECK(Until([&] { return env.Treatment("f") == "v2"; }));
    CHECK(env.Mode() == SyncMode::kStreaming);
    const auto modes = env.StreamingEvents(StreamingEventType::kSyncModeUpdate);
    CHECK(std::find(modes.begin(), modes.end(), event_data::kSyncModePolling) == modes.end());
}

SPLIT_TEST(push_short_lived_token_does_not_reauthenticate_immediately) {
    const Json claims{
        {"x-ably-capability", "{\"xxxx_xxxx_splits\":[\"subscribe\"]}"}, {"exp", 1700000030}, {"iat", 1700000000}};
    const auto jwt = "e30." + Base64(claims.dump()) + ".sig";
    Env env(Response{200, Json{{"pushEnabled", true}, {"token", jwt}}.dump()});
    CHECK(env.Connect(1));
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    CHECK_EQ(env.Requests("/v2/auth"), 1u);
}

// A token with a one-second lifetime is refreshed no sooner than the floor (half its lifetime would be
// 500 ms), so it cannot spin against the auth endpoint.
SPLIT_TEST(push_expired_token_refresh_is_floored) {
    const Json claims{
        {"x-ably-capability", "{\"xxxx_xxxx_splits\":[\"subscribe\"]}"}, {"exp", 1700000001}, {"iat", 1700000000}};
    const auto jwt = "e30." + Base64(claims.dump()) + ".sig";
    Env env(Response{200, Json{{"pushEnabled", true}, {"token", jwt}}.dump()},
            [](RuntimeConfig&, SyncTimings& t) { t.token_refresh_min = Millis(1000); });
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(2500);
    for (std::int64_t ts = 1; std::chrono::steady_clock::now() < end; ++ts) {
        env.hub.Send(MakeOccupancy("control_pri", 2, ts));
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    const auto auths = env.Requests("/v2/auth");
    CHECK(auths >= 2);
    CHECK(auths <= 4);
}

// The proactive token refresh waits while streaming is paused, and happens once it resumes.
SPLIT_TEST(push_token_refresh_is_postponed_while_streaming_is_paused) {
    Env env(TokenOk(), [](RuntimeConfig&, SyncTimings& t) { t.token_refresh_grace = Millis(3'599'000); });
    CHECK(env.Connect(1));
    env.hub.Send(MakeControl("STREAMING_PAUSED", 10));
    CHECK(Until([&] { return env.Mode() == SyncMode::kPolling; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(1600));
    CHECK_EQ(env.Requests("/v2/auth"), 1u);
    CHECK_EQ(env.hub.Connections(), 1u);
    CHECK(env.Mode() == SyncMode::kPolling);
    env.hub.Send(MakeControl("STREAMING_RESUMED", 11));
    CHECK(Until([&] { return env.hub.Connections() == 2; }));
    CHECK_EQ(env.Requests("/v2/auth"), 2u);
}

// The occupancy state survives a token refresh: a stale occupancy message on the new connection is
// still ignored, so it cannot pause streaming.
SPLIT_TEST(push_status_tracker_is_kept_across_token_refreshes) {
    Env env(TokenOk(), [](RuntimeConfig&, SyncTimings& t) { t.token_refresh_grace = Millis(3'599'000); });
    CHECK(env.Connect(1));
    env.hub.Send(MakeOccupancy("control_pri", 2, 100));
    CHECK(Until([&] { return env.hub.Connections() == 2; }));
    env.hub.Send(MakeOccupancy("control_pri", 0, 50));
    env.hub.Send(MakeOccupancy("control_sec", 0, 51));
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    CHECK(env.Mode() == SyncMode::kStreaming);
}

// The ERROR lines the SDK logged.
struct ErrorLog {
    std::mutex mutex;
    std::vector<std::string> lines;

    Logger logger() {
        return Logger([this](LogLevel level, const std::string& text) {
            if (level != LogLevel::kError) return;
            std::lock_guard<std::mutex> lock(mutex);
            lines.push_back(text);
        });
    }
    bool Has(const std::string& part) {
        std::lock_guard<std::mutex> lock(mutex);
        return std::any_of(lines.begin(), lines.end(),
                           [&](const std::string& l) { return l.find(part) != std::string::npos; });
    }
};

// An exception on the connection thread must not reach the host: the SDK logs it, polls, and connects again.
SPLIT_TEST(push_exception_on_the_connection_thread_is_contained) {
    ErrorLog errors;
    auto throws = std::make_shared<std::atomic<int>>(1);
    Env::Hooks hooks;
    hooks.on_telemetry = [throws](const PushTelemetry& e) {
        if (e.kind == PushTelemetry::Kind::kTokenRefresh && throws->fetch_sub(1) > 0) throw std::runtime_error("boom");
    };
    Env env(TokenOk(), [&](RuntimeConfig& c, SyncTimings&) { c.logger = errors.logger(); }, {}, hooks);
    CHECK(Until([&] { return errors.Has("Unexpected exception"); }));
    CHECK(Until([&] { return env.Mode() == SyncMode::kPolling; }));
    CHECK(env.Connect(1));
    CHECK_EQ(env.Requests("/v2/auth"), 2u);
    CHECK_EQ(env.Treatment("f"), "v1");
    CHECK(!errors.Has(kJwt));
}

// A flag fetch that throws something other than a SyncError must not end the flag worker.
SPLIT_TEST(push_exception_in_the_flag_worker_is_contained) {
    ErrorLog errors;
    auto armed = std::make_shared<std::atomic<bool>>(false);
    Env::Hooks hooks;
    hooks.sink = [armed](InternalEvent event, const NameSet&) {
        if (event == InternalEvent::kFlagsUpdated && armed->exchange(false)) throw std::runtime_error("boom");
    };
    Env env(TokenOk(), [&](RuntimeConfig& c, SyncTimings&) { c.logger = errors.logger(); }, {}, hooks);
    CHECK(env.Connect(1));
    env.Route("/api/splitChanges?since=1", Page({MakeFlag("f", 3, "v3")}, 1, 3));
    armed->store(true);
    env.hub.Send(Message("xxxx_xxxx_splits", Json{{"type", "SPLIT_UPDATE"}, {"changeNumber", 3}}, 2));
    CHECK(Until([&] { return errors.Has("Unexpected exception"); }));
    env.Route("/api/splitChanges?since=3", Page({MakeFlag("f", 4, "v4")}, 3, 4));
    env.hub.Send(Message("xxxx_xxxx_splits", Json{{"type", "SPLIT_UPDATE"}, {"changeNumber", 4}}, 3));
    CHECK(Until([&] { return env.Treatment("f") == "v4"; }));
    CHECK(env.Mode() == SyncMode::kStreaming);
}

// A full sync that throws while the supervisor switches to polling must not end the supervisor.
SPLIT_TEST(push_exception_in_the_supervisor_sync_is_contained) {
    ErrorLog errors;
    auto armed = std::make_shared<std::atomic<bool>>(false);
    Env::Hooks hooks;
    hooks.sink = [armed](InternalEvent event, const NameSet&) {
        if (event == InternalEvent::kFlagsUpdated && armed->exchange(false)) throw std::runtime_error("boom");
    };
    Env env(TokenOk(), [&](RuntimeConfig& c, SyncTimings&) { c.logger = errors.logger(); }, {}, hooks);
    CHECK(env.Connect(1));
    env.Route("/api/splitChanges?since=1", Page({MakeFlag("f", 3, "v3")}, 1, 3));
    armed->store(true);
    env.hub.Send(MakeOccupancy("control_pri", 0, 10));
    env.hub.Send(MakeOccupancy("control_sec", 0, 11));
    CHECK(Until([&] { return errors.Has("Unexpected exception"); }));
    CHECK(Until([&] { return env.Mode() == SyncMode::kPolling; }));
    env.hub.Send(MakeOccupancy("control_sec", 1, 12));
    CHECK(Until([&] { return env.Mode() == SyncMode::kStreaming; }));
}

// A poll that throws (here, from the event sink) must not end the process, even though the poll loop has
// a segments thread running; polling starts again and keeps applying changes.
SPLIT_TEST(push_exception_in_the_poll_loop_is_contained) {
    ErrorLog errors;
    auto armed = std::make_shared<std::atomic<bool>>(false);
    Env::Hooks hooks;
    hooks.sink = [armed](InternalEvent event, const NameSet&) {
        if (event == InternalEvent::kFlagsUpdated && armed->exchange(false)) throw std::runtime_error("boom");
    };
    Env env(
        Response{200, Json{{"pushEnabled", false}, {"token", ""}}.dump()},
        [&](RuntimeConfig& c, SyncTimings&) { c.logger = errors.logger(); }, {}, hooks);
    CHECK(Until([&] { return env.Mode() == SyncMode::kPolling; }));
    env.Route("/api/splitChanges?since=1", Page({MakeFlag("f", 3, "v3")}, 1, 3));
    armed->store(true);
    CHECK(Until([&] { return errors.Has("Unexpected exception in periodic polling"); }));
    env.Route("/api/splitChanges?since=3", Page({MakeFlag("f", 4, "v4")}, 3, 4));
    CHECK(Until([&] { return env.Treatment("f") == "v4"; }));
    CHECK(env.Mode() == SyncMode::kPolling);
}

SPLIT_TEST(push_segment_queue_overflow_recovers_memberships) {
    OverflowGate gate;
    Env env(TokenOk(), [&](RuntimeConfig& c, SyncTimings&) {
        c.logger = gate.logger();
        c.read_timeout = Millis(150'000);
    });
    env.Route("/api/segmentChanges/s1?since=-1", MakeSegment({"k"}, -1, 7));
    env.Route("/api/segmentChanges/s1?since=7", MakeSegment({}, 7, 7));
    CHECK(env.Connect(1));
    env.hub.Send(Message("xxxx_xxxx_splits",
                         Json{{"type", "SPLIT_UPDATE"},
                              {"changeNumber", 2},
                              {"pcn", 1},
                              {"c", 0},
                              {"d", Base64(MakeFlag("f2", 2, "in-segment", "s1").dump())}},
                         2));
    CHECK(Until([&] { return env.Treatment("f2") == "in-segment"; }));
    auto delayed = MakeSegment({}, 7, 8);
    delayed.body = Json{{"name", "s1"}, {"added", Json::array()}, {"removed", {"k"}}, {"since", 7}, {"till", 8}}.dump();
    env.Route("/api/segmentChanges/s1?since=7", gate.Hold(std::move(delayed)));
    env.Route("/api/segmentChanges/s1?since=8", MakeSegment({}, 8, 8));
    const auto update =
        Message("xxxx_xxxx_segments", Json{{"type", "SEGMENT_UPDATE"}, {"changeNumber", 8}, {"segmentName", "s1"}}, 3);
    const auto before = env.Requests("/segmentChanges/s1");
    env.hub.Send(update);
    CHECK(Until([&] { return env.Requests("/segmentChanges/s1") > before; }));
    std::string burst;
    for (int i = 0; i < 1100; ++i) burst += update;
    env.hub.Send(burst);
    CHECK(gate.WaitForOverflow());
    CHECK(Until([&] { return env.hub.Connections() >= 2; }, std::chrono::seconds(20)));
    CHECK_EQ(gate.status(), "overflow observed");
    CHECK(Until([&] { return env.rt->snapshot()->SegmentChangeNumber("s1") == 8; }));
    CHECK_EQ(env.Treatment("f2"), "off");
}
