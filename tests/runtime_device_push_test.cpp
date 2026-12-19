// Client-side (device mode) streaming: membership notifications and their fallbacks.

#include <zlib.h>

#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "check.hpp"
#include "core/hash.hpp"
#include "core/json.hpp"
#include "core/push.hpp"
#include "mock_server.hpp"
#include "split/client_side.hpp"

using namespace std::chrono_literals;
using split::core::Json;

namespace {

const char* kJwt =
    "eyJhbGciOiJIUzI1NiJ9."
    "eyJ4LWFibHktY2FwYWJpbGl0eSI6ICJ7XCJ4eHh4X3h4eHhfc3BsaXRzXCI6IFtcInN1YnNjcmliZVwiXSwgXCJ4eHh4X3h4eHhfc2VnbWVudHNc"
    "IjogW1wic3Vic2NyaWJlXCJdLCBcImNvbnRyb2xfcHJpXCI6IFtcInN1YnNjcmliZVwiLCBcImNoYW5uZWwtbWV0YWRhdGE6cHVibGlzaGVyc1wi"
    "XSwgXCJjb250cm9sX3NlY1wiOiBbXCJzdWJzY3JpYmVcIiwgXCJjaGFubmVsLW1ldGFkYXRhOnB1Ymxpc2hlcnNcIl19IiwgImV4cCI6IDE3MDAw"
    "MDM2MDAsICJpYXQiOiAxNzAwMDAwMDAwfQ.sig";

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

// zlib (window 15) or gzip (window 31) of `data`.
std::string Deflate(const std::string& data, int window_bits) {
    z_stream zs{};
    CHECK(deflateInit2(&zs, Z_BEST_COMPRESSION, Z_DEFLATED, window_bits, 8, Z_DEFAULT_STRATEGY) == Z_OK);
    std::string out(deflateBound(&zs, static_cast<uLong>(data.size())) + 32, '\0');
    zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.data()));
    zs.avail_in = static_cast<uInt>(data.size());
    zs.next_out = reinterpret_cast<Bytef*>(out.data());
    zs.avail_out = static_cast<uInt>(out.size());
    CHECK(deflate(&zs, Z_FINISH) == Z_STREAM_END);
    out.resize(zs.total_out);
    deflateEnd(&zs);
    return out;
}

std::string KeyListPayload(const std::vector<std::uint64_t>& added, const std::vector<std::uint64_t>& removed,
                           int window_bits = 15) {
    // Hashes travel as decimal numbers, which are larger than 2^53.
    std::string json = "{\"a\":[";
    for (std::size_t i = 0; i < added.size(); ++i) json += (i ? "," : "") + std::to_string(added[i]);
    json += "],\"r\":[";
    for (std::size_t i = 0; i < removed.size(); ++i) json += (i ? "," : "") + std::to_string(removed[i]);
    json += "]}";
    return Base64(Deflate(json, window_bits));
}

std::string BitmapPayload(const std::string& bitmap) { return Base64(Deflate(bitmap, 15)); }

// A bitmap of `bytes` bytes with exactly the bit of `hash` set.
std::string BitmapWith(std::uint64_t hash, std::size_t bytes) {
    std::string bitmap(bytes, '\0');
    const std::uint64_t index = static_cast<std::uint32_t>(hash) % (bytes * 8);
    bitmap[index / 8] = static_cast<char>(1u << (index % 8));
    return bitmap;
}

}  // namespace

SPLIT_TEST(membership_key_hash_is_murmur3_x64_128_of_the_utf8_key) {
    // The reference vector of MurmurHash3_x64_128, seed 0: e34bbc7bbc071b6c 7a433ca9c49a9347.
    CHECK_EQ(split::core::MembershipKeyHash("The quick brown fox jumps over the lazy dog"),
             std::uint64_t(0xe34bbc7bbc071b6cULL));
    CHECK_EQ(split::core::MembershipKeyHash(""), std::uint64_t(0));
    CHECK(split::core::MembershipKeyHash("a") != split::core::MembershipKeyHash("b"));
}

SPLIT_TEST(membership_bitmaps_select_by_the_low_32_bits_of_the_hash) {
    using namespace split::core;
    const std::uint64_t h = MembershipKeyHash("dev");
    const std::string bitmap = BitmapWith(h, 8);
    CHECK(BitmapContains(bitmap, h));
    CHECK(!BitmapContains(std::string(8, '\0'), h));
    CHECK(BitmapContains(std::string(8, '\xff'), h));
    // Only the low 32 bits count.
    CHECK(BitmapContains(bitmap, (h & 0xffffffffULL) | (0x1234567800000000ULL)));
    CHECK(!BitmapContains(std::string(), h));
    CHECK_EQ(DecodeBitmap(BitmapPayload(bitmap), Compression::kZlib), bitmap);
    bool threw = false;
    try {
        DecodeBitmap("%%%", Compression::kZlib);
    } catch (const ParseError&) {
        threw = true;
    }
    CHECK(threw);
}

SPLIT_TEST(membership_key_lists_accept_numbers_above_2_pow_53_and_both_compressions) {
    using namespace split::core;
    const std::uint64_t big = 18446744073709551615ULL;
    for (const int window : {15, 31}) {
        const auto list = DecodeKeyList(KeyListPayload({big, 7}, {9007199254740993ULL}, window),
                                        window == 15 ? Compression::kZlib : Compression::kGzip);
        CHECK((list.added == std::set<std::uint64_t>{7, big}));
        CHECK((list.removed == std::set<std::uint64_t>{9007199254740993ULL}));
    }
    // Strings work as well, and unknown fields are ignored.
    const auto text =
        DecodeKeyList(Base64(Deflate(R"({"a":["12","18446744073709551615"],"x":1})", 15)), Compression::kZlib);
    CHECK((text.added == std::set<std::uint64_t>{12, 18446744073709551615ULL}));
    CHECK(text.removed.empty());
    for (const char* bad : {R"([])", R"({"a":{}})", R"({"a":[-1]})", R"({"a":["x"]})", R"({"a":[1.5]})",
                            R"({"a":["99999999999999999999999"]})"}) {
        bool threw = false;
        try {
            DecodeKeyList(Base64(Deflate(bad, 15)), Compression::kZlib);
        } catch (const ParseError&) {
            threw = true;
        }
        CHECK(threw);
    }
}

SPLIT_TEST(membership_notifications_parse_and_delays_follow_interval_and_seed) {
    using namespace split::core;
    const Json inner{{"type", "MEMBERSHIPS_LS_UPDATE"},
                     {"cn", 12},
                     {"n", Json::array({"L1", "L2"})},
                     {"c", 2},
                     {"d", "abc"},
                     {"u", 2},
                     {"i", 5000},
                     {"h", 1},
                     {"s", 7}};
    const Json outer{{"id", "x"}, {"timestamp", 99}, {"channel", "xxxx_xxxx_memberships"}, {"data", inner.dump()}};
    const auto parsed = ParseIncomingEvent("message", outer.dump());
    CHECK(parsed.has_value());
    const auto* m = parsed ? std::get_if<MembershipUpdate>(&*parsed) : nullptr;
    CHECK(m != nullptr);
    if (m != nullptr) {
        CHECK(m->large);
        CHECK_EQ(m->change_number, std::int64_t(12));
        CHECK((m->names == std::vector<std::string>{"L1", "L2"}));
        CHECK(m->kind() == MembershipStrategy::kKeyList);
        CHECK_EQ(m->compression.value_or(-1), std::int64_t(2));
        CHECK_EQ(m->interval_ms.value_or(-1), std::int64_t(5000));
        const auto delay = MembershipDelay(*m, "dev");
        CHECK_EQ(delay.count(), static_cast<std::int64_t>(Murmur332("dev", 7) % 5000));
        MembershipUpdate none = *m;
        none.hash_function = 0;
        CHECK_EQ(MembershipDelay(none, "dev").count(), std::int64_t(0));
        MembershipUpdate dflt;
        CHECK(MembershipDelay(dflt, "dev").count() < 60'000);
        dflt.strategy = 99;
        CHECK(dflt.kind() == MembershipStrategy::kUnboundedFetch);
    }
    const Json ms{{"type", "MEMBERSHIPS_MS_UPDATE"}, {"cn", 1}};
    const auto small =
        ParseIncomingEvent("message", Json{{"channel", "c"}, {"data", ms.dump()}, {"timestamp", 1}}.dump());
    const auto* sm = small ? std::get_if<MembershipUpdate>(&*small) : nullptr;
    CHECK(sm != nullptr && !sm->large && sm->names.empty() && !sm->data);
    // A notification without its change number is rejected.
    bool threw = false;
    try {
        ParseIncomingEvent("message",
                           Json{{"channel", "c"}, {"data", Json{{"type", "MEMBERSHIPS_MS_UPDATE"}}.dump()}}.dump());
    } catch (const ParseError&) {
        threw = true;
    }
    CHECK(threw);
}

namespace {

bool EndsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

class Hub {
public:
    split_test::Response Respond() {
        split_test::Response r;
        r.stream = [this](const split_test::Writer& write) { Serve(write); };
        return r;
    }
    void Send(const std::string& text) {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& c : conns_) c->queue.push_back(text);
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
                changed_.wait(lock, [&] { return down_ || !conn->queue.empty(); });
                if (down_) break;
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

std::string SseMessage(const Json& inner, std::int64_t ts, const std::string& channel = "xxxx_xxxx_memberships") {
    const Json data{{"id", "x"}, {"timestamp", ts}, {"encoding", "json"}, {"channel", channel}, {"data", inner.dump()}};
    return "event: message\ndata: " + data.dump() + "\n\n";
}

std::string SseOccupancy(const std::string& channel, std::int64_t ts) {
    const Json data{{"id", "o"},
                    {"timestamp", ts},
                    {"encoding", "json"},
                    {"channel", std::string(split::core::kOccupancyPrefix) + channel},
                    {"data", Json{{"metrics", {{"publishers", 1}}}}.dump()},
                    {"name", "[meta]occupancy"}};
    return "event: message\ndata: " + data.dump() + "\n\n";
}

Json MembershipNotification(const char* type, std::int64_t cn, int strategy, Json names = Json::array(),
                            const std::string& data = {}, int compression = 2) {
    Json j{{"type", type}, {"cn", cn}, {"u", strategy}, {"h", 0}, {"n", std::move(names)}};
    if (!data.empty()) {
        j["d"] = data;
        j["c"] = compression;
    }
    return j;
}

Json SegmentFlag(const std::string& name, const std::string& matcher_type, const char* data_field,
                 const char* name_field, const std::string& segment) {
    Json matcher{{"keySelector", {{"trafficType", "user"}}},
                 {"matcherType", matcher_type},
                 {"negate", false},
                 {data_field, {{name_field, segment}}}};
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
        {"sets", Json::array()},
        {"conditions", Json::array({Json{{"conditionType", "ROLLOUT"},
                                         {"matcherGroup", {{"combiner", "AND"}, {"matchers", Json::array({matcher})}}},
                                         {"partitions", Json::array({Json{{"treatment", "on"}, {"size", 100}}})},
                                         {"label", "in segment"}}})}};
}

Json AttributeFlag(const std::string& name) {
    Json matcher{{"keySelector", {{"trafficType", "user"}, {"attribute", "plan"}}},
                 {"matcherType", "WHITELIST"},
                 {"negate", false},
                 {"whitelistMatcherData", {{"whitelist", Json::array({"gold"})}}}};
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
        {"sets", Json::array()},
        {"conditions", Json::array({Json{{"conditionType", "ROLLOUT"},
                                         {"matcherGroup", {{"combiner", "AND"}, {"matchers", Json::array({matcher})}}},
                                         {"partitions", Json::array({Json{{"treatment", "on"}, {"size", 100}}})},
                                         {"label", "plan"}}})}};
}

struct Backend {
    Hub hub;
    std::mutex mutex;
    std::vector<std::string> segments = {};
    std::vector<std::string> large = {"L1"};
    std::int64_t segments_cn = 1;
    std::int64_t large_cn = 1;
    int auth_status = 200;
    std::atomic<int> membership_delay_ms{0};
    // The change number a flag fetch after the first one reports (never below the one asked for), with no changes.
    std::atomic<std::int64_t> flags_till{0};
    std::vector<split_test::Request> memberships_requests;
    std::unique_ptr<split_test::MockServer> server;

    Backend() {
        server = std::make_unique<split_test::MockServer>([this](const split_test::Request& r) -> split_test::Response {
            if (EndsWith(r.path, "/splitChanges")) {
                const bool first = r.Param("since") == "-1";
                const Json flags =
                    first ? Json::array(
                                {SegmentFlag("seg", "IN_SEGMENT", "userDefinedSegmentMatcherData", "segmentName", "s1"),
                                 SegmentFlag("big", "IN_LARGE_SEGMENT", "userDefinedLargeSegmentMatcherData",
                                             "largeSegmentName", "L1"),
                                 AttributeFlag("plan")})
                          : Json::array();
                // A page that starts where the request did and ends at the later of that and `flags_till`.
                const std::int64_t since = first ? -1 : std::stoll(r.Param("since"));
                const std::int64_t till = first ? 10 : std::max(since, flags_till.load());
                return {200, Json{{"ff", {{"d", flags}, {"s", first ? -1 : since}, {"t", till}}},
                                  {"rbs", {{"d", Json::array()}, {"s", -1}, {"t", -1}}}}
                                 .dump()};
            }
            if (EndsWith(r.path, "/v2/auth")) {
                if (auth_status != 200) return {auth_status, "{}"};
                return {200, Json{{"pushEnabled", true}, {"token", kJwt}}.dump()};
            }
            if (EndsWith(r.path, "/sse")) return hub.Respond();
            if (r.raw_path.rfind("/api/memberships/", 0) == 0) {
                std::lock_guard<std::mutex> lock(mutex);
                memberships_requests.push_back(r);
                Json ms = Json::array();
                for (const auto& n : segments) ms.push_back({{"n", n}});
                Json ls = Json::array();
                for (const auto& n : large) ls.push_back({{"n", n}});
                return {200,
                        Json{{"ms", {{"k", ms}, {"cn", segments_cn}}}, {"ls", {{"k", ls}, {"cn", large_cn}}}}.dump(),
                        membership_delay_ms.load()};
            }
            return {200, ""};
        });
    }
    ~Backend() { hub.Shutdown(); }

    std::size_t MembershipFetches() {
        std::lock_guard<std::mutex> lock(mutex);
        return memberships_requests.size();
    }
    void SetMemberships(std::vector<std::string> ms, std::int64_t ms_cn, std::vector<std::string> ls,
                        std::int64_t ls_cn) {
        std::lock_guard<std::mutex> lock(mutex);
        segments = std::move(ms);
        segments_cn = ms_cn;
        large = std::move(ls);
        large_cn = ls_cn;
    }
};

template <typename F>
bool Until(F cond, std::chrono::milliseconds limit = 5s) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (!cond()) {
        if (std::chrono::steady_clock::now() > deadline) return false;
        std::this_thread::sleep_for(10ms);
    }
    return true;
}

// A client-side configuration plus the device key to create its factory with.
struct DeviceConfig {
    split::client_side::Config config;
    std::string key;
};

DeviceConfig StreamingConfig(const Backend& backend, const std::string& key) {
    DeviceConfig config;
    config.key = key;
    config.config.set_split_proxy(backend.server->Url());
    config.config.set_streaming_url(backend.server->Url());
    config.config.set_streaming_enabled(true);
    config.config.set_features_refresh_rate(100ms);
    config.config.set_segments_refresh_rate(100ms);
    config.config.set_impressions_mode(split::ImpressionsMode::kDebug);
    config.config.set_logger([](split::LogLevel, const std::string&) {});
    return config;
}

// A factory that is ready and streaming.
struct Streaming {
    Backend& backend;
    split::client_side::SplitFactory factory;
    std::int64_t ts = 100;

    Streaming(Backend& b, const std::string& key = "dev", const std::string& cache_dir = {})
        : backend(b), factory("device-sdk-key", key, [&] {
              auto config = StreamingConfig(b, key);
              if (!cache_dir.empty()) {
                  config.config.set_device_cache_directory(cache_dir);
              }
              return config.config;
          }()) {
        split_test::AwaitReady(factory, 10s);
        CHECK(Until([&] { return backend.hub.Connections() == 1; }));
        backend.hub.Send(SseOccupancy("control_pri", ++ts));
        backend.hub.Send(SseOccupancy("control_sec", ++ts));
        CHECK(Until([&] { return factory.status().mode == split::SyncMode::kStreaming; }));
        // Streaming took over from polling: the poll requests settle.
        std::this_thread::sleep_for(300ms);
    }
    std::string Treatment(const std::string& flag) { return factory.client().GetTreatment(flag); }
    void Send(const Json& notification) { backend.hub.Send(SseMessage(notification, ++ts)); }
};

}  // namespace

SPLIT_TEST(device_streaming_authenticates_for_the_key_and_takes_over_from_polling) {
    Backend backend;
    backend.SetMemberships({}, 1, {"L1"}, 1);
    Streaming s(backend);
    CHECK_EQ(s.Treatment("seg"), "off");
    CHECK_EQ(s.Treatment("big"), "on");

    const auto auth = backend.server->Requests("/v2/auth");
    CHECK(!auth.empty());
    if (!auth.empty()) CHECK_EQ(auth[0].raw_query, "s=1.3&users=dev");
    const auto streams = backend.server->Requests("/sse");
    CHECK_EQ(streams.size(), std::size_t(1));
    if (!streams.empty()) {
        CHECK_EQ(streams[0].Param("v"), "1.1");
        CHECK_EQ(streams[0].Param("accessToken"), kJwt);
        CHECK(!streams[0].Param("SplitSDKVersion").empty());
        CHECK_EQ(streams[0].Param("SplitSDKClientKey"), "-key");
    }
    // Polling stopped: nothing more is fetched while streaming is up.
    const auto fetches = backend.MembershipFetches();
    const auto flags = backend.server->Requests("/splitChanges").size();
    std::this_thread::sleep_for(500ms);
    CHECK_EQ(backend.MembershipFetches(), fetches);
    CHECK_EQ(backend.server->Requests("/splitChanges").size(), flags);
}

SPLIT_TEST(device_streaming_applies_key_list_and_removal_updates_without_fetching) {
    Backend backend;
    backend.SetMemberships({}, 1, {"L1"}, 1);
    Streaming s(backend);
    const std::uint64_t mine = split::core::MembershipKeyHash("dev");
    const std::uint64_t other = split::core::MembershipKeyHash("someone-else");
    const auto fetches = backend.MembershipFetches();

    // Added by hash, with the segment name from `n`.
    s.Send(MembershipNotification("MEMBERSHIPS_MS_UPDATE", 2, 2, Json::array({"s1"}), KeyListPayload({mine}, {})));
    CHECK(Until([&] { return s.Treatment("seg") == "on"; }));
    // Removed.
    s.Send(MembershipNotification("MEMBERSHIPS_MS_UPDATE", 3, 2, Json::array({"s1"}), KeyListPayload({other}, {mine})));
    CHECK(Until([&] { return s.Treatment("seg") == "off"; }));
    // Another key only: nothing changes. An older change number is dropped as well.
    s.Send(MembershipNotification("MEMBERSHIPS_MS_UPDATE", 4, 2, Json::array({"s1"}), KeyListPayload({other}, {})));
    s.Send(MembershipNotification("MEMBERSHIPS_MS_UPDATE", 2, 2, Json::array({"s1"}), KeyListPayload({mine}, {})));
    // Large segments have their own change numbers and removal updates.
    s.Send(MembershipNotification("MEMBERSHIPS_LS_UPDATE", 2, 3, Json::array({"L1"})));
    CHECK(Until([&] { return s.Treatment("big") == "off"; }));
    std::this_thread::sleep_for(300ms);
    CHECK_EQ(s.Treatment("seg"), "off");
    CHECK_EQ(backend.MembershipFetches(), fetches);
}

SPLIT_TEST(device_streaming_covers_every_served_key_and_routes_updates_by_key) {
    Backend backend;
    backend.SetMemberships({}, 1, {"L1"}, 1);
    Streaming s(backend);
    const std::uint64_t first = split::core::MembershipKeyHash("dev");
    const std::uint64_t second = split::core::MembershipKeyHash("dev2");
    CHECK_EQ(backend.server->Requests("/v2/auth").size(), std::size_t(1));

    // Serving a second key renews the token, so the stream covers its memberships channel too.
    auto other = s.factory.client("dev2");
    CHECK(split_test::Ready(other, 10s));
    CHECK(Until([&] { return backend.server->Requests("/v2/auth").size() >= 2; }));
    const auto auth = backend.server->Requests("/v2/auth");
    if (auth.size() >= 2) CHECK_EQ(auth.back().raw_query, "s=1.3&users=dev&users=dev2");
    CHECK(Until([&] { return backend.hub.Connections() >= 2; }));
    s.backend.hub.Send(SseOccupancy("control_pri", ++s.ts));
    s.backend.hub.Send(SseOccupancy("control_sec", ++s.ts));
    CHECK(Until([&] { return s.factory.status().mode == split::SyncMode::kStreaming; }));
    std::this_thread::sleep_for(300ms);

    auto bound = s.factory.client();
    CHECK_EQ(bound.GetTreatment("seg"), "off");
    CHECK_EQ(other.GetTreatment("seg"), "off");
    const auto fetches = backend.MembershipFetches();

    // The hash of the second key only: only that key moves, and nothing is fetched.
    s.Send(MembershipNotification("MEMBERSHIPS_MS_UPDATE", 2, 2, Json::array({"s1"}), KeyListPayload({second}, {})));
    CHECK(Until([&] { return other.GetTreatment("seg") == "on"; }));
    CHECK_EQ(bound.GetTreatment("seg"), "off");
    s.Send(
        MembershipNotification("MEMBERSHIPS_MS_UPDATE", 3, 2, Json::array({"s1"}), KeyListPayload({first}, {second})));
    CHECK(Until([&] { return bound.GetTreatment("seg") == "on"; }));
    CHECK(Until([&] { return other.GetTreatment("seg") == "off"; }));
    CHECK_EQ(backend.MembershipFetches(), fetches);

    // Dropping the key renews the token again, for the keys left.
    other.Destroy();
    CHECK(Until([&] { return backend.server->Requests("/v2/auth").size() >= 3; }));
    const auto renewed = backend.server->Requests("/v2/auth");
    if (renewed.size() >= 3) CHECK_EQ(renewed.back().raw_query, "s=1.3&users=dev");
}

// Adding or dropping a key renews the token by stopping the connection that is being opened. That is the SDK's
// own doing, so it must not be reported as a rejected connection (it was an ERROR line before), and a
// Destroy() while connecting must not report one either.
SPLIT_TEST(device_streaming_renewing_the_token_for_a_key_logs_no_error) {
    Backend backend;
    backend.SetMemberships({}, 1, {"L1"}, 1);
    auto config = StreamingConfig(backend, "dev");
    std::mutex mutex;
    std::vector<std::string> errors;
    config.config.set_log_level(split::LogLevel::kDebug);  // every line, as before levels existed
    config.config.set_logger([&](split::LogLevel level, const std::string& message) {
        if (level != split::LogLevel::kError) return;
        std::lock_guard<std::mutex> lock(mutex);
        errors.push_back(message);
    });
    {
        split::client_side::SplitFactory factory("device-sdk-key", "dev", config.config);
        split_test::AwaitReady(factory, 10s);
        CHECK(Until([&] { return backend.hub.Connections() == 1; }));
        for (int i = 0; i < 3; ++i) {
            auto other = factory.client("dev-extra-" + std::to_string(i));
            CHECK(split_test::Ready(other, 10s));
            other.Destroy();
        }
        CHECK(Until([&] { return backend.server->Requests("/v2/auth").size() >= 2; }));
        std::this_thread::sleep_for(500ms);
        factory.Destroy();
    }
    std::lock_guard<std::mutex> lock(mutex);
    CHECK_EQ(errors.size(), std::size_t(0));
    for (const std::string& line : errors) std::cerr << "unexpected error line: " << line << "\n";
}

// Destroy() cuts a membership request that is still out. That is the SDK stopping, not a failed fetch, so it
// must not be reported as an error.
SPLIT_TEST(device_destroy_during_a_membership_fetch_logs_no_error) {
    Backend backend;
    backend.SetMemberships({}, 1, {"L1"}, 1);
    auto config = StreamingConfig(backend, "dev");
    std::mutex mutex;
    std::vector<std::string> errors;
    config.config.set_log_level(split::LogLevel::kDebug);  // every line, as before levels existed
    config.config.set_logger([&](split::LogLevel level, const std::string& message) {
        if (level != split::LogLevel::kError) return;
        std::lock_guard<std::mutex> lock(mutex);
        errors.push_back(message);
    });
    split::client_side::SplitFactory factory("device-sdk-key", "dev", config.config);
    split_test::AwaitReady(factory, 10s);
    backend.membership_delay_ms = 3000;
    const auto fetches = backend.MembershipFetches();
    auto slow = factory.client("slow-key");
    CHECK(Until([&] { return backend.MembershipFetches() > fetches; }));
    std::this_thread::sleep_for(200ms);  // the request is now waiting on the server
    factory.Destroy();
    std::lock_guard<std::mutex> lock(mutex);
    CHECK_EQ(errors.size(), std::size_t(0));
    for (const std::string& line : errors) std::cerr << "unexpected error line: " << line << "\n";
}

// A large-segment notification names key hashes, so it moves only the key it lists, and nothing is fetched. A
// SPLIT_KILL has no key: every served key sees the killed flag.
SPLIT_TEST(device_streaming_routes_large_segment_updates_by_key_and_kills_reach_every_key) {
    Backend backend;
    backend.SetMemberships({}, 1, {"L1"}, 1);
    Streaming s(backend);
    auto other = s.factory.client("dev2");
    CHECK(split_test::Ready(other, 10s));
    CHECK(Until([&] { return backend.hub.Connections() >= 2; }));
    s.backend.hub.Send(SseOccupancy("control_pri", ++s.ts));
    CHECK(Until([&] { return s.factory.status().mode == split::SyncMode::kStreaming; }));
    std::this_thread::sleep_for(300ms);
    auto bound = s.factory.client();
    CHECK_EQ(bound.GetTreatment("big"), "on");
    CHECK_EQ(other.GetTreatment("big"), "on");
    const auto fetches = backend.MembershipFetches();

    // The second key leaves the large segment; the first keeps it.
    const std::uint64_t second = split::core::MembershipKeyHash("dev2");
    s.Send(MembershipNotification("MEMBERSHIPS_LS_UPDATE", 2, 2, Json::array({"L1"}), KeyListPayload({}, {second})));
    CHECK(Until([&] { return other.GetTreatment("big") == "off"; }));
    CHECK_EQ(bound.GetTreatment("big"), "on");
    // A notification for a key nobody serves changes neither.
    const std::uint64_t stranger = split::core::MembershipKeyHash("someone-else");
    s.Send(MembershipNotification("MEMBERSHIPS_LS_UPDATE", 3, 2, Json::array({"L1"}), KeyListPayload({}, {stranger})));
    std::this_thread::sleep_for(300ms);
    CHECK_EQ(bound.GetTreatment("big"), "on");
    CHECK_EQ(other.GetTreatment("big"), "off");
    CHECK_EQ(backend.MembershipFetches(), fetches);

    // A kill is not tied to a key.
    s.backend.hub.Send(SseMessage(
        Json{{"type", "SPLIT_KILL"}, {"changeNumber", 11}, {"splitName", "big"}, {"defaultTreatment", "killed"}},
        ++s.ts, "xxxx_xxxx_splits"));
    CHECK(Until([&] { return bound.GetTreatment("big") == "killed" && other.GetTreatment("big") == "killed"; }));
}

// STREAMING_RESET makes the stream authenticate again, for every key being served, and reconnect.
SPLIT_TEST(device_streaming_reset_reauthenticates_for_every_served_key_and_reconnects) {
    Backend backend;
    backend.SetMemberships({}, 1, {"L1"}, 1);
    Streaming s(backend);
    auto other = s.factory.client("dev2");
    CHECK(split_test::Ready(other, 10s));
    CHECK(Until([&] { return backend.hub.Connections() >= 2; }));
    s.backend.hub.Send(SseOccupancy("control_pri", ++s.ts));
    CHECK(Until([&] { return s.factory.status().mode == split::SyncMode::kStreaming; }));
    std::this_thread::sleep_for(300ms);
    const auto auths = backend.server->Requests("/v2/auth").size();
    const auto connections = backend.hub.Connections();

    s.Send(Json{{"type", "CONTROL"}, {"controlType", "STREAMING_RESET"}});
    CHECK(Until([&] { return backend.server->Requests("/v2/auth").size() > auths; }));
    const auto reauth = backend.server->Requests("/v2/auth");
    if (reauth.size() > auths) CHECK_EQ(reauth[auths].raw_query, "s=1.3&users=dev&users=dev2");
    CHECK(Until([&] { return backend.hub.Connections() > connections; }));
    s.backend.hub.Send(SseOccupancy("control_pri", ++s.ts));
    CHECK(Until([&] { return s.factory.status().mode == split::SyncMode::kStreaming; }));
}

SPLIT_TEST(device_streaming_fetches_for_unbounded_and_bounded_updates_and_revalidates) {
    Backend backend;
    backend.SetMemberships({}, 1, {"L1"}, 1);
    Streaming s(backend);
    const std::uint64_t mine = split::core::MembershipKeyHash("dev");
    auto fetches = backend.MembershipFetches();

    // Unbounded: everyone fetches. The request revalidates through the CDN.
    backend.SetMemberships({"s1"}, 5, {"L1"}, 1);
    s.Send(MembershipNotification("MEMBERSHIPS_MS_UPDATE", 5, 0));
    CHECK(Until([&] { return s.Treatment("seg") == "on"; }));
    CHECK(backend.MembershipFetches() > fetches);
    {
        std::lock_guard<std::mutex> lock(backend.mutex);
        CHECK_EQ(backend.memberships_requests.back().header("cache-control"), "no-cache");
    }

    // Bounded, bitmap without this key: no fetch.
    fetches = backend.MembershipFetches();
    s.Send(MembershipNotification("MEMBERSHIPS_MS_UPDATE", 6, 1, Json::array(), BitmapPayload(std::string(8, '\0'))));
    std::this_thread::sleep_for(400ms);
    CHECK_EQ(backend.MembershipFetches(), fetches);
    CHECK_EQ(s.Treatment("seg"), "on");

    // Bounded, bitmap with this key: fetch.
    backend.SetMemberships({}, 7, {"L1"}, 1);
    s.Send(MembershipNotification("MEMBERSHIPS_MS_UPDATE", 7, 1, Json::array(), BitmapPayload(BitmapWith(mine, 8))));
    CHECK(Until([&] { return s.Treatment("seg") == "off"; }));
    CHECK(backend.MembershipFetches() > fetches);

    // A payload that cannot be read falls back to a fetch.
    fetches = backend.MembershipFetches();
    backend.SetMemberships({"s1"}, 9, {"L1"}, 1);
    s.Send(MembershipNotification("MEMBERSHIPS_MS_UPDATE", 9, 2, Json::array({"s1"}), "%%%not-base64"));
    CHECK(Until([&] { return s.Treatment("seg") == "on"; }));
    CHECK(backend.MembershipFetches() > fetches);
}

SPLIT_TEST(device_streaming_falls_back_to_polling_when_authentication_fails) {
    Backend backend;
    backend.auth_status = 500;
    backend.SetMemberships({"s1"}, 1, {}, 1);
    split::client_side::SplitFactory factory("device-sdk-key", "dev", StreamingConfig(backend, "dev").config);
    split_test::AwaitReady(factory, 10s);
    CHECK_EQ(factory.client().GetTreatment("seg"), "on");
    CHECK(Until([&] { return factory.status().mode == split::SyncMode::kPolling; }));
    // Polling keeps memberships current.
    backend.SetMemberships({}, 2, {}, 1);
    CHECK(Until([&] { return factory.client().GetTreatment("seg") == "off"; }));
    CHECK_EQ(backend.hub.Connections(), std::size_t(0));
}

SPLIT_TEST(device_streaming_can_be_turned_off) {
    Backend backend;
    backend.SetMemberships({"s1"}, 1, {}, 1);
    auto config = StreamingConfig(backend, "dev");
    config.config.set_streaming_enabled(false);
    split::client_side::SplitFactory factory("device-sdk-key", config.key, config.config);
    split_test::AwaitReady(factory, 10s);
    CHECK(Until([&] { return factory.status().mode == split::SyncMode::kPolling; }));
    CHECK(backend.server->Requests("/v2/auth").empty());
    CHECK(backend.server->Requests("/sse").empty());
}

namespace {

// A fresh cache directory, removed when the test ends.
struct CacheDir {
    std::filesystem::path path;
    CacheDir() {
        static std::atomic<int> counter{0};
        std::random_device random;
        path = std::filesystem::temp_directory_path() /
               ("split-push-cache-" + std::to_string(random()) + "-" + std::to_string(counter++));
        std::filesystem::remove_all(path);
    }
    ~CacheDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    // The saved cache document, or null.
    Json Document() const {
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(path, ec)) {
            if (entry.path().extension() != ".json") continue;
            std::ifstream in(entry.path(), std::ios::binary);
            std::stringstream ss;
            ss << in.rdbuf();
            return Json::parse(ss.str(), nullptr, false);
        }
        return nullptr;
    }
    // The cached definition of one feature flag, or null.
    Json Flag(const std::string& name) const {
        const Json doc = Document();
        if (!doc.is_object()) return nullptr;
        for (const auto& raw : doc["ff"]["d"]) {
            if (raw.value("name", "") == name) return raw;
        }
        return nullptr;
    }
};

}  // namespace

// An instant update is stored in memory without a fetch, so the cache has to record it too: otherwise the next
// start reads an old definition under a newer change number and never fetches the difference.
SPLIT_TEST(device_streaming_instant_updates_reach_the_device_cache) {
    Backend backend;
    backend.SetMemberships({}, 1, {"L1"}, 1);
    CacheDir dir;
    {
        Streaming s(backend, "dev", dir.path.string());
        CHECK_EQ(s.Treatment("plan"), "off");
        Json flag = AttributeFlag("plan");
        flag["changeNumber"] = 11;
        flag["defaultTreatment"] = "instant";
        s.backend.hub.Send(SseMessage(
            Json{{"type", "SPLIT_UPDATE"}, {"changeNumber", 11}, {"pcn", 10}, {"c", 0}, {"d", Base64(flag.dump())}},
            ++s.ts, "xxxx_xxxx_splits"));
        CHECK(Until([&] { return s.Treatment("plan") == "instant"; }));

        const Json rbs{{"name", "r1"},
                       {"trafficTypeName", "user"},
                       {"changeNumber", 5},
                       {"status", "ACTIVE"},
                       {"excluded", {{"keys", Json::array()}, {"segments", Json::array()}}},
                       {"conditions", Json::array()}};
        s.backend.hub.Send(SseMessage(
            Json{{"type", "RB_SEGMENT_UPDATE"}, {"changeNumber", 5}, {"pcn", -1}, {"c", 0}, {"d", Base64(rbs.dump())}},
            ++s.ts, "xxxx_xxxx_splits"));
        CHECK(Until([&] { return s.factory.status().mode == split::SyncMode::kStreaming; }));
        std::this_thread::sleep_for(300ms);
        s.factory.Destroy();
    }
    const Json doc = dir.Document();
    CHECK(doc.is_object());
    const Json cached = dir.Flag("plan");
    CHECK(cached.is_object());
    CHECK_EQ(cached.value("defaultTreatment", ""), "instant");
    CHECK_EQ(cached.value("changeNumber", std::int64_t(0)), std::int64_t(11));
    CHECK_EQ(doc["ff"]["t"].get<std::int64_t>(), std::int64_t(11));
    CHECK_EQ(doc["rbs"]["t"].get<std::int64_t>(), std::int64_t(5));
    CHECK_EQ(doc["rbs"]["d"].size(), std::size_t(1));
}

// An instant update is in the cache, then a notification leads to a fetch that finds no change and moves the change
// number on: the cache keeps the instant definition and the newer change number, so a restart reads both.
SPLIT_TEST(device_streaming_a_no_change_fetch_after_an_instant_update_keeps_the_cached_definition) {
    Backend backend;
    backend.SetMemberships({}, 1, {"L1"}, 1);
    CacheDir dir;
    {
        Streaming s(backend, "dev", dir.path.string());
        CHECK_EQ(s.Treatment("plan"), "off");
        Json flag = AttributeFlag("plan");
        flag["changeNumber"] = 11;
        flag["defaultTreatment"] = "instant";
        s.backend.hub.Send(SseMessage(
            Json{{"type", "SPLIT_UPDATE"}, {"changeNumber", 11}, {"pcn", 10}, {"c", 0}, {"d", Base64(flag.dump())}},
            ++s.ts, "xxxx_xxxx_splits"));
        CHECK(Until([&] { return s.Treatment("plan") == "instant"; }));

        // Change number 12 arrives without a definition, so the SDK fetches; the fetch reports 12 and no flags.
        const auto fetches = s.backend.server->Requests("/splitChanges").size();
        s.backend.flags_till = 12;
        s.backend.hub.Send(
            SseMessage(Json{{"type", "SPLIT_UPDATE"}, {"changeNumber", 12}, {"pcn", 11}}, ++s.ts, "xxxx_xxxx_splits"));
        CHECK(Until([&] { return s.backend.server->Requests("/splitChanges").size() > fetches; }));
        std::this_thread::sleep_for(300ms);
        CHECK_EQ(s.Treatment("plan"), "instant");
        s.factory.Destroy();
    }
    const Json doc = dir.Document();
    CHECK(doc.is_object());
    const Json cached = dir.Flag("plan");
    CHECK(cached.is_object());
    CHECK_EQ(cached.value("defaultTreatment", ""), "instant");
    CHECK_EQ(cached.value("changeNumber", std::int64_t(0)), std::int64_t(11));
    CHECK_EQ(doc["ff"]["t"].get<std::int64_t>(), std::int64_t(12));
}

SPLIT_TEST(device_streaming_kills_reach_the_device_cache) {
    Backend backend;
    backend.SetMemberships({}, 1, {"L1"}, 1);
    CacheDir dir;
    {
        Streaming s(backend, "dev", dir.path.string());
        CHECK_EQ(s.Treatment("plan"), "off");
        s.backend.hub.Send(SseMessage(
            Json{{"type", "SPLIT_KILL"}, {"changeNumber", 11}, {"splitName", "plan"}, {"defaultTreatment", "dead"}},
            ++s.ts, "xxxx_xxxx_splits"));
        CHECK(Until([&] { return s.Treatment("plan") == "dead"; }));
        std::this_thread::sleep_for(300ms);
        s.factory.Destroy();
    }
    const Json cached = dir.Flag("plan");
    CHECK(cached.is_object());
    CHECK(cached.value("killed", false));
    CHECK_EQ(cached.value("defaultTreatment", ""), "dead");
    CHECK_EQ(cached.value("changeNumber", std::int64_t(0)), std::int64_t(11));
}

namespace {

split::client_side::Config ClientConfig(const Backend& backend) {
    split::client_side::Config config;
    config.set_split_proxy(backend.server->Url());
    config.set_streaming_url(backend.server->Url());
    config.set_streaming_enabled(false);
    config.set_features_refresh_rate(100ms);
    config.set_segments_refresh_rate(100ms);
    config.set_impressions_mode(split::ImpressionsMode::kDebug);
    config.set_logger([](split::LogLevel, const std::string&) {});
    return config;
}

std::size_t PostedEvents(Backend& backend, const std::string& contains = {}) {
    std::size_t n = 0;
    for (const auto& r : backend.server->Requests("/events/bulk")) {
        for (const auto& e : Json::parse(r.body)) n += contains.empty() || e.dump().find(contains) != std::string::npos;
    }
    return n;
}

}  // namespace

SPLIT_TEST(client_events_first_push_window_sends_before_a_full_period) {
    Backend backend;
    backend.SetMemberships({"s1"}, 1, {}, 1);
    auto config = ClientConfig(backend);
    config.set_events_push_rate(std::chrono::minutes(10));
    config.set_events_first_push_window(300ms);
    split::client_side::SplitFactory factory("device-sdk-key", split::Key("dev"), config);
    split_test::AwaitReady(factory, 10s);
    CHECK(factory.client().Track("user", "checkout"));
    CHECK(Until([&] { return PostedEvents(backend) == 1; }, 5s));
    factory.Destroy();
}

#ifndef _WIN32
// The factory survives a fork() as the parent. The copy the child inherits must not hang on locks or on
// threads that exist only in the parent, and a factory made in the child works.
SPLIT_TEST(client_inherited_through_fork_returns_control_and_a_new_one_works) {
    // AddressSanitizer's runtime locks are not fork-safe: under ASan this hung or failed in most of 15 runs on
    // GCC 11 and GCC 13 (see the note in fork_test.cpp).
#if defined(__SANITIZE_ADDRESS__)
    SKIP_TEST("fork under ASan can hang or kill the child (sanitizer runtime locks)");
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
    SKIP_TEST("fork under ASan can hang or kill the child (sanitizer runtime locks)");
#endif
#endif
    Backend backend;
    backend.SetMemberships({"s1"}, 1, {}, 1);
    auto factory =
        std::make_unique<split::client_side::SplitFactory>("device-sdk-key", split::Key("dev"), ClientConfig(backend));
    split_test::AwaitReady(*factory, 10s);
    auto client = factory->client();
    CHECK_EQ(client.GetTreatment("seg"), "on");

    const pid_t pid = ::fork();
    CHECK(pid >= 0);
    if (pid == 0) {
        ::alarm(30);
        int code = 0;
        try {
            if (client.GetTreatment("seg") != "control")
                code = 1;
            else if (client.Track("user", "checkout"))
                code = 6;
            else if (client.IsReady())
                code = 7;
            else {
                factory->Destroy();
                factory.reset();  // must not join the threads that are not here
                split::client_side::SplitFactory own("device-sdk-key", split::Key("dev"), ClientConfig(backend));
                split_test::AwaitReady(own, 10s);
                if (own.client().GetTreatment("seg") != "on") code = 8;
                own.Destroy();
            }
        } catch (...) {
            code = 9;
        }
        ::_exit(code);
    }
    int status = 0;
    CHECK_EQ(::waitpid(pid, &status, 0), pid);
    CHECK(WIFEXITED(status));
    CHECK_EQ(WIFEXITED(status) ? WEXITSTATUS(status) : -1, 0);
    CHECK_EQ(client.GetTreatment("seg"), "on");
    factory->Destroy();
}
#endif
