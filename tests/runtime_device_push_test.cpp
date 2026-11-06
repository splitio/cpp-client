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
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "check.hpp"
#include "core/hash.hpp"
#include "core/json.hpp"
#include "core/push.hpp"
#include "mock_server.hpp"
#include "split/client.hpp"
#include "split/split.hpp"

#include <filesystem>
#include <fstream>
#include <random>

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
                return {200, Json{{"ff", {{"d", flags}, {"s", first ? -1 : 10}, {"t", 10}}},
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
                        Json{{"ms", {{"k", ms}, {"cn", segments_cn}}}, {"ls", {{"k", ls}, {"cn", large_cn}}}}.dump()};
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
struct DeviceConfig : split::Config {
    std::string key;
};

DeviceConfig StreamingConfig(const Backend& backend, const std::string& key) {
    DeviceConfig config;
    config.key = key;
    config.urls = split::ServiceUrls::FromSplitProxy(backend.server->Url());
    config.urls.streaming = backend.server->Url();
    config.streaming_enabled = true;
    config.features_refresh_rate = 100ms;
    config.segments_refresh_rate = 100ms;
    config.impressions_mode = split::ImpressionsMode::kDebug;
    config.logger = [](split::LogLevel, const std::string&) {};
    return config;
}

// A factory that is ready and streaming.
struct Streaming {
    Backend& backend;
    split::ClientSideFactory factory;
    std::int64_t ts = 100;

    Streaming(Backend& b, const std::string& key = "dev")
        : backend(b), factory("device-sdk-key", key, StreamingConfig(b, key)) {
        factory.BlockUntilReady(10s);
        CHECK(Until([&] { return backend.hub.Connections() == 1; }));
        backend.hub.Send(SseOccupancy("control_pri", ++ts));
        backend.hub.Send(SseOccupancy("control_sec", ++ts));
        CHECK(Until([&] { return factory.status().mode == split::SyncMode::kStreaming; }));
        // Streaming took over from polling: the poll requests settle.
        std::this_thread::sleep_for(300ms);
    }
    std::string Treatment(const std::string& flag) { return factory.client().GetTreatment("dev", flag); }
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
    split::ClientSideFactory factory("device-sdk-key", "dev", StreamingConfig(backend, "dev"));
    factory.BlockUntilReady(10s);
    CHECK_EQ(factory.client().GetTreatment("dev", "seg"), "on");
    CHECK(Until([&] { return factory.status().mode == split::SyncMode::kPolling; }));
    // Polling keeps memberships current.
    backend.SetMemberships({}, 2, {}, 1);
    CHECK(Until([&] { return factory.client().GetTreatment("dev", "seg") == "off"; }));
    CHECK_EQ(backend.hub.Connections(), std::size_t(0));
}

SPLIT_TEST(device_streaming_can_be_turned_off) {
    Backend backend;
    backend.SetMemberships({"s1"}, 1, {}, 1);
    auto config = StreamingConfig(backend, "dev");
    config.streaming_enabled = false;
    split::ClientSideFactory factory("device-sdk-key", config.key, config);
    factory.BlockUntilReady(10s);
    CHECK(Until([&] { return factory.status().mode == split::SyncMode::kPolling; }));
    CHECK(backend.server->Requests("/v2/auth").empty());
    CHECK(backend.server->Requests("/sse").empty());
}

namespace {

struct ClientTempDir {
    std::filesystem::path path;
    ClientTempDir() {
        static std::atomic<int> counter{0};
        std::random_device random;
        path = std::filesystem::temp_directory_path() /
               ("split-client-test-" + std::to_string(random()) + "-" + std::to_string(counter++));
    }
    ~ClientTempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

split::Config ClientConfig(const Backend& backend) {
    auto config = split::client::Client::DefaultConfig();
    config.urls = split::ServiceUrls::FromSplitProxy(backend.server->Url());
    config.urls.streaming = backend.server->Url();
    config.streaming_enabled = false;
    config.features_refresh_rate = 100ms;
    config.segments_refresh_rate = 100ms;
    config.impressions_mode = split::ImpressionsMode::kDebug;
    config.logger = [](split::LogLevel, const std::string&) {};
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

SPLIT_TEST(client_defaults_suit_devices) {
    const auto config = split::client::Client::DefaultConfig();
    CHECK(config.streaming_enabled);
    CHECK(config.features_refresh_rate == std::chrono::seconds(60));
    CHECK(config.segments_refresh_rate == std::chrono::seconds(60));
    CHECK(config.events_push_rate == std::chrono::seconds(60));
    CHECK(config.events_first_push_window == std::chrono::seconds(10));
}

SPLIT_TEST(client_is_bound_to_its_identity_and_merges_attributes_per_call) {
    Backend backend;
    backend.SetMemberships({"s1"}, 1, {}, 1);
    split::client::Client client("device-sdk-key", "dev", ClientConfig(backend));
    client.BlockUntilReady(10s);
    CHECK_EQ(client.MatchingKey(), "dev");
    CHECK(client.factory().DeviceKey() == std::optional<std::string>("dev"));
    CHECK_EQ(client.GetTreatment("seg"), "on");
    CHECK_EQ(client.GetTreatment("plan"), "off");

    CHECK(client.SetAttribute("plan", std::string("gold")));
    CHECK_EQ(client.GetTreatment("plan"), "on");
    CHECK((client.GetAttribute("plan") == std::optional<split::Value>(std::string("gold"))));
    // A per-call attribute wins; the bound one is untouched.
    const split::Attributes silver{{"plan", std::string("silver")}};
    CHECK_EQ(client.GetTreatment("plan", &silver), "off");
    CHECK_EQ(client.GetTreatment("plan"), "on");
    CHECK((client.GetTreatments({"plan", "seg"}) == split::Treatments{{"plan", "on"}, {"seg", "on"}}));
    CHECK_EQ(client.GetTreatmentDetails("plan").treatment, "on");

    CHECK(!client.SetAttribute("", std::string("x")));
    CHECK(!client.SetAttributes({{"ok", std::string("x")}, {"", std::string("y")}}));
    CHECK(client.GetAttributes().size() == 1);
    CHECK(client.RemoveAttribute("plan"));
    CHECK(!client.RemoveAttribute("plan"));
    CHECK_EQ(client.GetTreatment("plan"), "off");
    CHECK(client.SetAttributes({{"plan", std::string("gold")}, {"x", std::int64_t(1)}}));
    client.ClearAttributes();
    CHECK(client.GetAttributes().empty());
    CHECK_EQ(client.GetTreatment("plan"), "off");

    // Events use the bound key and the default traffic type, or the one passed.
    CHECK(client.Track("checkout", 3.0));
    CHECK(client.Track("other", std::nullopt, nullptr, std::string("device")));
    CHECK(client.Flush(10s));
    CHECK_EQ(PostedEvents(backend, "\"key\":\"dev\""), std::size_t(2));
    CHECK_EQ(PostedEvents(backend, "\"trafficTypeName\":\"user\""), std::size_t(1));
    CHECK_EQ(PostedEvents(backend, "\"trafficTypeName\":\"device\""), std::size_t(1));
    client.Destroy();
    CHECK_EQ(client.GetTreatment("seg"), "control");
}

SPLIT_TEST(client_try_create_returns_the_client_or_the_error_without_throwing) {
    Backend backend;
    backend.SetMemberships({"s1"}, 1, {}, 1);
    auto created = split::client::Client::TryCreate("device-sdk-key", "dev", ClientConfig(backend));
    CHECK(created.ok() && !created.error);
    created.value->BlockUntilReady(10s);
    CHECK_EQ(created.value->MatchingKey(), "dev");
    CHECK_EQ(created.value->GetTreatment("seg"), "on");
    created.value->Destroy();

    const auto bad_key = split::client::Client::TryCreate("", "dev", ClientConfig(backend));
    CHECK(!bad_key.ok() && bad_key.error->kind() == split::SdkError::Kind::kInvalidSdkKey);
    const auto bad_identity = split::client::Client::TryCreate("device-sdk-key", "", ClientConfig(backend));
    CHECK(!bad_identity.ok() && bad_identity.error->kind() == split::SdkError::Kind::kStart);
    // persistent_attributes without a cache directory is rejected by the constructor.
    split::client::Options options;
    options.persistent_attributes = true;
    const auto no_directory = split::client::Client::TryCreate("device-sdk-key", "dev", ClientConfig(backend), options);
    CHECK(!no_directory.ok() && no_directory.error->kind() == split::SdkError::Kind::kStart);
}

SPLIT_TEST(client_attributes_can_persist_between_runs_and_need_a_cache_directory) {
    ClientTempDir dir;
    Backend backend;
    backend.SetMemberships({}, 1, {}, 1);
    auto config = ClientConfig(backend);
    config.device_cache = split::Config::DeviceCacheConfig{};
    config.device_cache->directory = dir.path.string();
    split::client::Options options;
    options.persistent_attributes = true;
    {
        split::client::Client client("device-sdk-key", "dev", config, options);
        client.BlockUntilReady(10s);
        CHECK_EQ(client.GetTreatment("plan"), "off");
        CHECK(client.SetAttribute("plan", std::string("gold")));
        CHECK(client.SetAttribute("tags", std::vector<std::string>{"a", "b"}));
        client.Destroy();
    }
    {
        split::client::Client client("device-sdk-key", "dev", config, options);
        client.BlockUntilReady(10s);
        CHECK_EQ(client.GetTreatment("plan"), "on");
        CHECK(client.GetAttributes().size() == 2);
        client.Destroy();
    }
    {
        // Another identity has its own attributes.
        split::client::Client client("device-sdk-key", "other", config, options);
        client.BlockUntilReady(10s);
        CHECK(client.GetAttributes().empty());
        client.Destroy();
    }
    {
        // Without the option nothing is read or written.
        split::client::Client client("device-sdk-key", "dev", config);
        CHECK(client.GetAttributes().empty());
        client.Destroy();
    }
    bool threw = false;
    try {
        split::client::Client client("device-sdk-key", "dev", ClientConfig(backend), options);
    } catch (const split::SdkError&) {
        threw = true;
    }
    CHECK(threw);
}

SPLIT_TEST(client_events_first_push_window_sends_before_a_full_period) {
    Backend backend;
    backend.SetMemberships({"s1"}, 1, {}, 1);
    auto config = ClientConfig(backend);
    config.events_push_rate = std::chrono::minutes(10);
    config.events_first_push_window = 300ms;
    split::client::Client client("device-sdk-key", "dev", config);
    client.BlockUntilReady(10s);
    CHECK(client.Track("checkout"));
    CHECK(Until([&] { return PostedEvents(backend) == 1; }, 5s));
    client.Destroy();
}

#ifndef _WIN32
// The client survives a fork() as the parent. The copy the child inherits must not hang on the
// attribute lock or on threads that exist only in the parent, and a client made in the child works.
SPLIT_TEST(client_inherited_through_fork_returns_control_and_a_new_one_works) {
    Backend backend;
    backend.SetMemberships({"s1"}, 1, {}, 1);
    auto client = std::make_unique<split::client::Client>("device-sdk-key", "dev", ClientConfig(backend));
    client->BlockUntilReady(10s);
    CHECK(client->SetAttribute("plan", std::string("gold")));
    CHECK_EQ(client->GetTreatment("seg"), "on");

    const pid_t pid = ::fork();
    CHECK(pid >= 0);
    if (pid == 0) {
        ::alarm(30);
        int code = 0;
        try {
            if (client->GetTreatment("seg") != "control")
                code = 1;
            else if (client->GetTreatment("plan") != "control")
                code = 2;
            else if (client->SetAttribute("plan", std::string("silver")))
                code = 3;
            else if (client->GetAttribute("plan").has_value())
                code = 4;
            else if (!client->GetAttributes().empty())
                code = 5;
            else if (client->Track("checkout"))
                code = 6;
            else if (client->IsReady())
                code = 7;
            else {
                client->Destroy();
                client.reset();  // must not join the threads that are not here
                split::client::Client own("device-sdk-key", "dev", ClientConfig(backend));
                own.BlockUntilReady(10s);
                if (own.GetTreatment("seg") != "on") code = 8;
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
    CHECK_EQ(client->GetTreatment("plan"), "on");
    client->Destroy();
}
#endif
