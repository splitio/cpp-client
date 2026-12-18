// Redis consumer tests. The URL and validation tests always run; the round trips need a server:
//   SPLIT_TEST_REDIS=host:port               single node
//   SPLIT_TEST_REDIS_SENTINEL=host:port      a sentinel watching master "mymaster"
//   SPLIT_TEST_REDIS_CLUSTER=host:port,...   cluster nodes
// TLS (SPLIT_TEST_REDIS_TLS_CA is the PEM CA that issued the server certificates):
//   SPLIT_TEST_REDIS_TLS=host:port           a TLS node whose certificate names host
//   SPLIT_TEST_REDIS_TLS_OTHER_HOST=address  optional: reaches that node, not in its certificate
//   SPLIT_TEST_REDIS_TLS_CLUSTER=host:port,... TLS cluster nodes, certificates naming the
//                                            configured host and the announced addresses
//   SPLIT_TEST_REDIS_TLS_SENTINEL=host:port  a TLS sentinel watching master "mymaster", same rule
// A case whose variables are unset is reported as skipped; SPLIT_TEST_REQUIRE_FIXTURES makes
// that a failure (see tests/check.hpp). The redis_fake_* cases use a local fake node instead.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "check.hpp"
#include "core/json.hpp"
#include "server_config.hpp"
#include "server_side/redis.hpp"
#include "server_side/settings.hpp"
#include "split/server_side.hpp"
#include "split/version.hpp"

using namespace split::runtime;
using split::core::Json;

namespace {

// Whether every fixture variable is set; the case is marked skipped for each missing one.
bool Have(std::initializer_list<const char*> envs) {
    bool all = true;
    for (const char* env : envs) {
        if (split_test::Fixture(env) == nullptr) {
            split_test::RecordSkip(env, __FILE__, __LINE__);
            all = false;
        }
    }
    return all;
}

std::vector<std::pair<std::string, int>> Nodes(const char* env) {
    std::vector<std::pair<std::string, int>> out;
    const char* raw = split_test::Fixture(env);
    if (raw == nullptr) return out;
    std::string text(raw);
    std::size_t start = 0;
    while (start < text.size()) {
        auto comma = text.find(',', start);
        if (comma == std::string::npos) comma = text.size();
        const std::string item = text.substr(start, comma - start);
        const auto colon = item.rfind(':');
        if (colon != std::string::npos) out.emplace_back(item.substr(0, colon), std::stoi(item.substr(colon + 1)));
        start = comma + 1;
    }
    return out;
}

Json MakeFlag(const std::string& name, const std::string& treatment, const std::string& segment) {
    return Json{
        {"name", name},
        {"seed", 7},
        {"killed", false},
        {"defaultTreatment", "off"},
        {"trafficTypeName", "user"},
        {"status", "ACTIVE"},
        {"changeNumber", 5},
        {"sets", {"s1"}},
        {"algo", 2},
        {"conditions",
         Json::array(
             {Json{{"conditionType", "ROLLOUT"},
                   {"label", "rule"},
                   {"matcherGroup",
                    {{"combiner", "AND"},
                     {"matchers", Json::array({Json{{"matcherType", "IN_SEGMENT"},
                                                    {"negate", false},
                                                    {"userDefinedSegmentMatcherData", {{"segmentName", segment}}}}})}}},
                   {"partitions", Json::array({Json{{"treatment", treatment}, {"size", 100}}})}}})}};
}

std::string Str(const RedisReply& r) { return r.str; }

split::RedisConfig TlsNode(const std::string& host, int port, std::optional<std::string> server_name = std::nullopt) {
    split::RedisConfig redis;
    redis.host = host;
    redis.port = port;
    redis.connect_timeout = std::chrono::milliseconds(2000);
    redis.max_retries = 0;
    split::RedisConfig::Tls tls;
    if (const char* ca = split_test::Fixture("SPLIT_TEST_REDIS_TLS_CA")) tls.ca_cert_file = ca;
    tls.server_name = std::move(server_name);
    redis.tls = tls;
    return redis;
}

// A server-side Config that uses `redis`; the tests build the internal RedisConfig directly, field by field.
split::server_side::Config ConfigWithRedis(const split::RedisConfig& redis) {
    split::server_side::Settings settings;
    settings.redis = redis;
    return split::server_side::MakeConfig(std::move(settings));
}

bool Pings(const split::RedisConfig& redis) {
    try {
        RedisBackend backend(redis);
        backend.Ping();
        return true;
    } catch (const StoreError&) {
        return false;
    }
}

// Loads one flag, its segment, a flag set and the traffic type, evaluates through the SDK,
// then checks what the SDK wrote back.
void RoundTrip(const split::RedisConfig& redis) {
    RedisBackend admin(redis);
    const std::vector<std::string> written = {"SPLITIO.impressions", "SPLITIO.events", "SPLITIO.impressions.count",
                                              "SPLITIO.telemetry.latencies", "SPLITIO.telemetry.init"};
    std::vector<RedisCommand> setup;
    for (const auto& k : written) setup.push_back({"DEL", admin.key(k)});
    setup.push_back({"SET", admin.key("SPLITIO.split.rf1"), MakeFlag("rf1", "on", "rseg").dump()});
    setup.push_back({"SADD", admin.key("SPLITIO.segment.rseg"), "k1"});
    setup.push_back({"SADD", admin.key("SPLITIO.flagSet.s1"), "rf1"});
    setup.push_back({"SET", admin.key("SPLITIO.trafficType.user"), "1"});
    admin.Pipeline(setup, true);

    split::server_side::Config cfg = ConfigWithRedis(redis);
    cfg.set_machine_ip("10.0.0.1");
    cfg.set_machine_name("host-a");
    cfg.set_logger([](split::LogLevel, const std::string&) {});
    {
        split::server_side::SplitFactory factory("redis-sdk-key", cfg);
        factory.BlockUntilReady(std::chrono::seconds(5));
        auto client = factory.client();
        CHECK_EQ(client.GetTreatment("k1", "rf1"), "on");
        CHECK_EQ(client.GetTreatment("k2", "rf1"), "off");
        CHECK((client.GetTreatmentsByFlagSet("k1", "s1") == split::Treatments{{"rf1", "on"}}));
        CHECK(client.Track("k1", "user", "click", 1.0));
        const auto names = factory.manager().Names();
        CHECK(std::find(names.begin(), names.end(), "rf1") != names.end());
        factory.Destroy();
    }
    const auto r = admin.Pipeline({{"LRANGE", admin.key("SPLITIO.impressions"), "0", "-1"},
                                   {"TTL", admin.key("SPLITIO.impressions")},
                                   {"LRANGE", admin.key("SPLITIO.events"), "0", "-1"},
                                   {"HGETALL", admin.key("SPLITIO.impressions.count")},
                                   {"HGETALL", admin.key("SPLITIO.telemetry.latencies")},
                                   {"HGET", admin.key("SPLITIO.telemetry.init"),
                                    std::string(split::ServerSideSdkVersion()) + "/host-a/10.0.0.1"}},
                                  true);
    CHECK_EQ(r[0].elements.size(), 2u);
    if (r[0].elements.size() == 2) {
        const auto first = Json::parse(Str(r[0].elements[0]));
        CHECK(first["i"]["k"] == "k1" && first["i"]["f"] == "rf1" && first["i"]["t"] == "on");
        CHECK(Str(r[0].elements[0]).rfind("{\"m\": {\"s\": \"cpp_mt-", 0) == 0);
    }
    CHECK(r[1].integer > 3500 && r[1].integer <= 3600);
    CHECK_EQ(r[2].elements.size(), 1u);
    CHECK(!r[3].elements.empty());
    CHECK(!r[4].elements.empty());
    CHECK(r[5].type == RedisReply::Type::kString &&
          Json::parse(r[5].str) == Json::parse("{\"aF\": 1, \"rF\": 0, \"sT\": \"redis\", \"oM\": 1, \"t\": []}"));
}

void LargeBatch(const split::RedisConfig& redis) {
    RedisBackend backend(redis);
    backend.Pipeline({{"DEL", backend.key("SPLITIO.impressions")}}, true);
    Write w{Write::Kind::kImpressions, {}, {}, {}, {}};
    for (int i = 0; i < 2500; ++i) w.items.push_back("{\"n\": " + std::to_string(i) + "}");
    backend.write({w, Write{Write::Kind::kLatency, {}, {}, "v/n/i/treatment/0", {}}});
    const auto r = backend.Pipeline(
        {{"LLEN", backend.key("SPLITIO.impressions")}, {"LINDEX", backend.key("SPLITIO.impressions"), "2499"}}, true);
    CHECK_EQ(r[0].integer, 2500);
    CHECK_EQ(r[1].str, "{\"n\": 2499}");
}

}  // namespace

SPLIT_TEST(redis_urls_parse_like_redis_py) {
    const auto a = ParseRedisUrl("redis://localhost");
    CHECK(!a.tls && a.host == "localhost" && a.port == 6379 && a.db == 0 && !a.username && !a.password);
    const auto b = ParseRedisUrl("rediss://user:p%40ss@cache.example:6380/3");
    CHECK(b.tls && b.host == "cache.example" && b.port == 6380 && b.db == 3);
    CHECK(b.username == std::optional<std::string>("user") && b.password == std::optional<std::string>("p@ss"));
    const auto c = ParseRedisUrl("redis://:secret@[::1]:7000");
    CHECK(c.host == "::1" && c.port == 7000 && !c.username && c.password == std::optional<std::string>("secret"));
    for (const char* bad : {"http://x", "redis://", "redis://h:0", "redis://h:99999", "redis://h/x"}) {
        bool threw = false;
        try {
            ParseRedisUrl(bad);
        } catch (const StoreError&) {
            threw = true;
        }
        CHECK(threw);
    }
}

SPLIT_TEST(redis_keys_carry_the_prefix_and_the_cluster_hash_tag) {
    split::RedisConfig single;
    single.prefix = "app";
    CHECK_EQ(RedisBackend(single).key("SPLITIO.split.f"), "app.SPLITIO.split.f");
    CHECK_EQ(RedisBackend(split::RedisConfig{}).key("SPLITIO.split.f"), "SPLITIO.split.f");
    split::RedisConfig cluster;
    cluster.topology = split::RedisConfig::Topology::kCluster;
    cluster.cluster_nodes = {{"localhost", 7000}};
    CHECK_EQ(RedisBackend(cluster).key("SPLITIO.split.f"), "{SPLITIO}.SPLITIO.split.f");
    cluster.prefix = "app";
    cluster.key_hash_tag = "{tag}";
    CHECK_EQ(RedisBackend(cluster).key("SPLITIO.split.f"), "{tag}app.SPLITIO.split.f");
    for (const char* bad : {"tag", "{}", "{a}{b}", "{a"}) {
        cluster.key_hash_tag = bad;
        bool threw = false;
        try {
            RedisBackend backend(cluster);
        } catch (const StoreError&) {
            threw = true;
        }
        CHECK(threw);
    }
}

SPLIT_TEST(redis_unreachable_server_fails_reads_and_keeps_the_sdk_not_ready) {
    split::RedisConfig redis;
    redis.port = 1;
    redis.connect_timeout = std::chrono::milliseconds(200);
    RedisBackend backend(redis);
    bool threw = false;
    try {
        backend.Ping();
    } catch (const StoreError&) {
        threw = true;
    }
    CHECK(threw);
    split::server_side::Config cfg = ConfigWithRedis(redis);
    cfg.set_logger([](split::LogLevel, const std::string&) {});
    split::server_side::SplitFactory factory("redis-down-key", cfg);
    CHECK(!factory.IsReady());
    CHECK_EQ(factory.client().GetTreatment("k1", "f1"), "control");
    factory.Destroy();
}

SPLIT_TEST(redis_verified_tls_is_refused_without_identity_verification) {
    // Without hiredis verify_name (or without TLS at all) verified TLS must not start.
    split::RedisConfig redis;
    redis.tls = split::RedisConfig::Tls{};
    bool threw = false;
    try {
        RedisBackend backend(redis);
    } catch (const StoreError&) {
        threw = true;
    }
    CHECK_EQ(threw, !RedisTlsVerifiesIdentity());
    if (!RedisTlsVerifiesIdentity()) return;
    redis.tls->server_name = "";
    threw = false;
    try {
        RedisBackend backend(redis);
    } catch (const StoreError&) {
        threw = true;
    }
    CHECK(threw);
}

SPLIT_TEST(redis_tls_verifies_the_endpoint_identity) {
    if (!Have({"SPLIT_TEST_REDIS_TLS", "SPLIT_TEST_REDIS_TLS_CA"})) return;
    const auto n = Nodes("SPLIT_TEST_REDIS_TLS");
    CHECK(!n.empty());
    if (n.empty()) return;
    const auto& [host, port] = n[0];
    CHECK(Pings(TlsNode(host, port)));
    // The certificate does not carry the expected identity.
    CHECK(!Pings(TlsNode(host, port, "wrong.invalid")));
    // The certificate is not from a trusted CA.
    auto untrusted = TlsNode(host, port);
    untrusted.tls->ca_cert_file.reset();
    CHECK(!Pings(untrusted));
    auto insecure = untrusted;
    insecure.tls->insecure = true;
    CHECK(Pings(insecure));
    split::RedisConfig url = TlsNode(host, port);
    url.topology = split::RedisConfig::Topology::kUrl;
    url.url = "rediss://" + host + ":" + std::to_string(port) + "/1";
    CHECK(Pings(url));
    if (const char* other = split_test::Fixture("SPLIT_TEST_REDIS_TLS_OTHER_HOST")) {
        // Same server, reached by an address its certificate does not name.
        CHECK(!Pings(TlsNode(other, port)));
        CHECK(Pings(TlsNode(other, port, host)));
        auto other_insecure = TlsNode(other, port);
        other_insecure.tls->insecure = true;
        CHECK(Pings(other_insecure));
    }
    auto prefixed = TlsNode(host, port);
    prefixed.prefix = "cpptls";
    RoundTrip(prefixed);
}

SPLIT_TEST(redis_tls_cluster_round_trip) {
    if (!Have({"SPLIT_TEST_REDIS_TLS_CLUSTER", "SPLIT_TEST_REDIS_TLS_CA"})) return;
    const auto n = Nodes("SPLIT_TEST_REDIS_TLS_CLUSTER");
    CHECK(!n.empty());
    if (n.empty()) return;
    split::RedisConfig redis = TlsNode(n[0].first, n[0].second);
    redis.topology = split::RedisConfig::Topology::kCluster;
    redis.cluster_nodes = n;
    redis.prefix = "cpptls";
    redis.max_retries = 1;
    RoundTrip(redis);
    // An explicit identity applies to every node, including those named by MOVED replies.
    redis.tls->server_name = n[0].first;
    RoundTrip(redis);
}

SPLIT_TEST(redis_tls_sentinel_round_trip) {
    if (!Have({"SPLIT_TEST_REDIS_TLS_SENTINEL", "SPLIT_TEST_REDIS_TLS_CA"})) return;
    const auto n = Nodes("SPLIT_TEST_REDIS_TLS_SENTINEL");
    CHECK(!n.empty());
    if (n.empty()) return;
    split::RedisConfig redis = TlsNode(n[0].first, n[0].second);
    redis.topology = split::RedisConfig::Topology::kSentinel;
    redis.sentinels = n;
    redis.master_service = "mymaster";
    redis.prefix = "cpptls";
    RoundTrip(redis);
    // An explicit identity applies to the sentinels and to the master they name.
    redis.tls->server_name = n[0].first;
    RoundTrip(redis);
}

SPLIT_TEST(redis_single_node_round_trip) {
    if (!Have({"SPLIT_TEST_REDIS"})) return;
    const auto n = Nodes("SPLIT_TEST_REDIS");
    CHECK(!n.empty());
    if (n.empty()) return;
    split::RedisConfig redis;
    redis.host = n[0].first;
    redis.port = n[0].second;
    redis.prefix = "cpptest";
    RoundTrip(redis);
    LargeBatch(redis);
    split::RedisConfig url;
    url.topology = split::RedisConfig::Topology::kUrl;
    url.url = "redis://" + n[0].first + ":" + std::to_string(n[0].second) + "/2";
    url.prefix = "cpptest";
    RoundTrip(url);
}

SPLIT_TEST(redis_sentinel_round_trip) {
    if (!Have({"SPLIT_TEST_REDIS_SENTINEL"})) return;
    const auto n = Nodes("SPLIT_TEST_REDIS_SENTINEL");
    CHECK(!n.empty());
    if (n.empty()) return;
    split::RedisConfig redis;
    redis.topology = split::RedisConfig::Topology::kSentinel;
    redis.sentinels = n;
    redis.master_service = "mymaster";
    redis.prefix = "cpptest";
    RoundTrip(redis);
}

SPLIT_TEST(redis_cluster_round_trip) {
    if (!Have({"SPLIT_TEST_REDIS_CLUSTER"})) return;
    const auto n = Nodes("SPLIT_TEST_REDIS_CLUSTER");
    CHECK(!n.empty());
    if (n.empty()) return;
    split::RedisConfig redis;
    redis.topology = split::RedisConfig::Topology::kCluster;
    redis.cluster_nodes = n;
    redis.prefix = "cpptest";
    RoundTrip(redis);
    LargeBatch(redis);
}

#ifndef _WIN32
namespace {

// A scripted Redis node on 127.0.0.1 speaking enough RESP for the backend; each connection is
// served on its own thread.
class FakeRedis {
public:
    struct Reply {
        std::string data;
        // Close the connection after sending `data`.
        bool close = false;
    };
    using Handler = std::function<Reply(int conn, const std::vector<std::string>& command)>;

    explicit FakeRedis(Handler handler) : handler_(std::move(handler)) {
        fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t len = sizeof(addr);
        if (::bind(fd_, reinterpret_cast<sockaddr*>(&addr), len) != 0 || ::listen(fd_, 16) != 0 ||
            ::getsockname(fd_, reinterpret_cast<sockaddr*>(&addr), &len) != 0) {
            throw std::runtime_error("fake Redis could not listen");
        }
        port_ = ntohs(addr.sin_port);
        acceptor_ = std::thread([this] { AcceptLoop(); });
    }
    ~FakeRedis() {
        stop_ = true;
        acceptor_.join();
        for (auto& t : workers_) t.join();
        ::close(fd_);
    }
    FakeRedis(const FakeRedis&) = delete;
    FakeRedis& operator=(const FakeRedis&) = delete;

    int port() const { return port_; }
    // Commands received named `name`.
    int Count(const std::string& name) const {
        std::lock_guard<std::mutex> lock(mutex_);
        return static_cast<int>(std::count_if(received_.begin(), received_.end(),
                                              [&](const auto& c) { return !c.empty() && c[0] == name; }));
    }

private:
    static bool Parse(std::string& buf, std::vector<std::string>& out) {
        out.clear();
        if (buf.empty() || buf[0] != '*') return false;
        auto end = buf.find("\r\n");
        if (end == std::string::npos) return false;
        const int n = std::stoi(buf.substr(1, end - 1));
        std::size_t at = end + 2;
        for (int i = 0; i < n; ++i) {
            if (at >= buf.size() || buf[at] != '$') return false;
            end = buf.find("\r\n", at);
            if (end == std::string::npos) return false;
            const auto size = std::stoul(buf.substr(at + 1, end - at - 1));
            if (buf.size() < end + 2 + size + 2) return false;
            out.push_back(buf.substr(end + 2, size));
            at = end + 2 + size + 2;
        }
        buf.erase(0, at);
        return true;
    }

    void AcceptLoop() {
        int next = 0;
        while (!stop_) {
            pollfd p{fd_, POLLIN, 0};
            if (::poll(&p, 1, 20) <= 0) continue;
            const int c = ::accept(fd_, nullptr, nullptr);
            if (c < 0) continue;
            const int id = next++;
            workers_.emplace_back([this, c, id] { Serve(c, id); });
        }
    }

    void Serve(int c, int id) {
        std::string buf;
        std::vector<std::string> command;
        bool open = true;
        while (open && !stop_) {
            pollfd p{c, POLLIN, 0};
            if (::poll(&p, 1, 20) <= 0) continue;
            char chunk[4096];
            const auto n = ::recv(c, chunk, sizeof(chunk), 0);
            if (n <= 0) break;
            buf.append(chunk, static_cast<std::size_t>(n));
            while (open && Parse(buf, command)) {
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    received_.push_back(command);
                }
                const Reply r = handler_(id, command);
                if (!r.data.empty()) ::send(c, r.data.data(), r.data.size(), 0);
                open = !r.close;
            }
        }
        ::close(c);
    }

    Handler handler_;
    int fd_ = -1;
    int port_ = 0;
    std::atomic<bool> stop_{false};
    std::thread acceptor_;
    std::vector<std::thread> workers_;
    mutable std::mutex mutex_;
    std::vector<std::vector<std::string>> received_;
};

std::string Bulk(const std::string& s) { return "$" + std::to_string(s.size()) + "\r\n" + s + "\r\n"; }

// A node that runs MULTI/EXEC transactions, answering 1 to every queued command.
struct Transactions {
    std::mutex mutex;
    std::map<int, int> queued;  // by connection, while in MULTI

    FakeRedis::Reply operator()(int conn, const std::vector<std::string>& cmd) {
        std::lock_guard<std::mutex> lock(mutex);
        if (cmd[0] == "MULTI") {
            queued[conn] = 0;
            return {"+OK\r\n"};
        }
        if (cmd[0] == "EXEC") {
            std::string out = "*" + std::to_string(queued[conn]) + "\r\n";
            for (int i = 0; i < queued[conn]; ++i) out += ":1\r\n";
            queued.erase(conn);
            return {out};
        }
        if (queued.count(conn) > 0) {
            ++queued[conn];
            return {"+QUEUED\r\n"};
        }
        if (cmd[0] == "PING") return {"+PONG\r\n"};
        return {":1\r\n"};
    }
};

split::core::Event MakeEvent(const std::string& key) {
    split::core::Event e;
    e.key = key;
    e.traffic_type_name = "user";
    e.event_type_id = "click";
    e.timestamp = 5;
    e.size = 1024;
    return e;
}

split::RedisConfig Local(int port) {
    split::RedisConfig redis;
    redis.host = "127.0.0.1";
    redis.port = port;
    redis.connect_timeout = std::chrono::milliseconds(1000);
    redis.socket_timeout = std::chrono::milliseconds(1000);
    return redis;
}

std::unique_ptr<Consumer> ConsumerOver(std::shared_ptr<RedisBackend> backend) {
    RuntimeConfig config = ServerRuntimeConfig("fake-redis-key");
    return std::make_unique<Consumer>(config, std::move(backend), std::nullopt);
}

// Ignores SIGPIPE while a fake node may close connections.
struct IgnoreSigpipe {
    void (*previous)(int) = std::signal(SIGPIPE, SIG_IGN);
    ~IgnoreSigpipe() { std::signal(SIGPIPE, previous); }
};

}  // namespace

SPLIT_TEST(redis_fake_cluster_follows_ask_for_one_request) {
    const IgnoreSigpipe guard;
    std::atomic<int> source_port{0};
    std::atomic<int> target_port{0};
    // The slot is migrating from the source to the target, which serves a request after ASKING.
    FakeRedis source([&](int, const std::vector<std::string>& cmd) -> FakeRedis::Reply {
        if (cmd[0] == "MULTI") return {"+OK\r\n"};
        if (cmd[0] == "EXEC") return {"-EXECABORT Transaction discarded because of previous errors.\r\n"};
        return {"-ASK 1234 127.0.0.1:" + std::to_string(target_port.load()) + "\r\n"};
    });
    source_port = source.port();
    std::mutex mutex;
    std::map<int, bool> asking;
    std::map<int, bool> multi;
    Transactions transactions;
    FakeRedis target([&](int conn, const std::vector<std::string>& cmd) -> FakeRedis::Reply {
        {
            // ASKING lasts for the next command, or until EXEC when a MULTI follows it.
            std::lock_guard<std::mutex> lock(mutex);
            if (cmd[0] == "ASKING") {
                asking[conn] = true;
                return {"+OK\r\n"};
            }
            if (!asking[conn]) return {"-MOVED 1234 127.0.0.1:" + std::to_string(source_port.load()) + "\r\n"};
            if (cmd[0] == "MULTI") {
                multi[conn] = true;
            } else if (cmd[0] == "EXEC" || !multi[conn]) {
                multi[conn] = false;
                asking[conn] = false;
            }
        }
        if (cmd[0] == "MGET") return {"*1\r\n" + Bulk(MakeFlag("f1", "on", "seg").dump())};
        return transactions(conn, cmd);
    });
    target_port = target.port();
    split::RedisConfig redis;
    redis.topology = split::RedisConfig::Topology::kCluster;
    redis.cluster_nodes = {{"127.0.0.1", source.port()}};
    redis.socket_timeout = std::chrono::milliseconds(1000);
    RedisBackend backend(redis);
    for (int i = 0; i < 2; ++i) {
        const auto flags = backend.Flags({"f1"});
        CHECK(flags.size() == 1 && flags[0] && flags[0]->name == "f1");
    }
    // ASK does not move the slot owner: every read starts at the source again.
    CHECK_EQ(source.Count("MGET"), 2);
    CHECK_EQ(target.Count("MGET"), 2);
    CHECK_EQ(target.Count("ASKING"), 2);
    bool stored = true;
    try {
        backend.write({Write{Write::Kind::kEvents, {"e1"}, {}, {}, {}}});
    } catch (const StoreError&) {
        stored = false;
    }
    CHECK(stored);
    CHECK_EQ(source.Count("EXEC"), 1);
    CHECK_EQ(target.Count("EXEC"), 1);
    CHECK_EQ(target.Count("RPUSH"), 1);
}

SPLIT_TEST(redis_fake_readonly_master_is_dropped_so_the_sentinel_is_asked_again) {
    const IgnoreSigpipe guard;
    // The old master was demoted: it rejects writes, so the transaction is discarded.
    FakeRedis demoted([](int, const std::vector<std::string>& cmd) -> FakeRedis::Reply {
        if (cmd[0] == "PING") return {"+PONG\r\n"};
        if (cmd[0] == "MULTI") return {"+OK\r\n"};
        if (cmd[0] == "EXEC") return {"-EXECABORT Transaction discarded because of previous errors.\r\n"};
        return {"-READONLY You can't write against a read only replica.\r\n"};
    });
    Transactions transactions;
    FakeRedis promoted(std::ref(transactions));
    std::atomic<int> lookups{0};
    FakeRedis sentinel([&](int, const std::vector<std::string>&) -> FakeRedis::Reply {
        const int port = lookups++ == 0 ? demoted.port() : promoted.port();
        return {"*2\r\n" + Bulk("127.0.0.1") + Bulk(std::to_string(port))};
    });
    split::RedisConfig redis;
    redis.topology = split::RedisConfig::Topology::kSentinel;
    redis.sentinels = {{"127.0.0.1", sentinel.port()}};
    redis.master_service = "mymaster";
    redis.socket_timeout = std::chrono::milliseconds(1000);
    auto backend = std::make_shared<RedisBackend>(redis);
    backend->Ping();  // pools a connection to the old master
    auto consumer = ConsumerOver(backend);
    CHECK(consumer->recorder()->RecordEvent(MakeEvent("u1"), 0));
    CHECK_EQ(demoted.Count("EXEC"), 1);
    CHECK_EQ(promoted.Count("EXEC"), 1);
    CHECK_EQ(lookups.load(), 2);
}

SPLIT_TEST(redis_fake_lost_transaction_reply_is_not_retried) {
    const IgnoreSigpipe guard;
    // The transaction runs, then the connection drops before the reply.
    Transactions transactions;
    FakeRedis node([&](int conn, const std::vector<std::string>& cmd) -> FakeRedis::Reply {
        if (cmd[0] == "EXEC") return {"", true};
        return transactions(conn, cmd);
    });
    auto backend = std::make_shared<RedisBackend>(Local(node.port()));
    bool uncertain = false;
    try {
        backend->write({Write{Write::Kind::kEvents, {"e0"}, {}, {}, {}}});
    } catch (const UncertainWriteError&) {
        uncertain = true;
    }
    CHECK(uncertain);
    auto consumer = ConsumerOver(backend);
    auto& recorder = *consumer->recorder();
    CHECK(!recorder.RecordEvent(MakeEvent("u1"), 0));
    CHECK_EQ(node.Count("EXEC"), 2);
    CHECK_EQ(recorder.telemetry()->counter(Counter::kEventsDropped), 1);
    // Counts that may have been stored are not kept for another write.
    split::core::DecoratedImpression d;
    d.impression.key_name = "k";
    d.impression.feature = "f1";
    d.impression.treatment = "on";
    d.impression.time = 1000;
    RuntimeConfig none_config = ServerRuntimeConfig("fake-redis-key");
    none_config.impressions_mode = split::core::ImpressionsMode::kNone;
    Consumer none(none_config, backend, std::nullopt);
    none.recorder()->RecordTreatment(Operation::Eval(split::core::Method::kTreatment), 0, {d});
    CHECK(!none.recorder()->FlushCounts());
    CHECK(none.recorder()->FlushCounts());
    CHECK_EQ(node.Count("EXEC"), 3);
}

SPLIT_TEST(redis_fake_list_writes_work_on_redis_6_and_set_the_ttl_once) {
    const IgnoreSigpipe guard;
    // Like Redis 6: EXPIRE takes no option, and an error while queuing aborts the transaction.
    std::mutex mutex;
    std::map<int, std::vector<std::string>> queued;
    std::set<int> aborted;
    std::vector<std::vector<std::string>> expires;
    FakeRedis node([&](int conn, const std::vector<std::string>& cmd) -> FakeRedis::Reply {
        std::lock_guard<std::mutex> lock(mutex);
        if (cmd[0] == "MULTI") {
            queued[conn].clear();
            aborted.erase(conn);
            return {"+OK\r\n"};
        }
        const bool in_multi = queued.count(conn) > 0;
        if (cmd[0] == "EXPIRE" && cmd.size() != 3) {
            if (in_multi) aborted.insert(conn);
            return {"-ERR wrong number of arguments for 'expire' command\r\n"};
        }
        if (cmd[0] == "EXEC") {
            const auto names = queued[conn];
            queued.erase(conn);
            if (aborted.count(conn) > 0) return {"-EXECABORT Transaction discarded because of previous errors.\r\n"};
            std::string out = "*" + std::to_string(names.size()) + "\r\n";
            for (const auto& name : names) out += name == "TTL" ? ":-2\r\n" : ":1\r\n";
            return {out};
        }
        if (in_multi) {
            queued[conn].push_back(cmd[0]);
            return {"+QUEUED\r\n"};
        }
        if (cmd[0] == "EXPIRE") expires.push_back(cmd);
        if (cmd[0] == "PING") return {"+PONG\r\n"};
        return {":1\r\n"};
    });
    RedisBackend backend(Local(node.port()));
    backend.write({Write{Write::Kind::kImpressions, {"i0", "i1"}, {}, {}, {}},
                   Write{Write::Kind::kEvents, {"e0"}, {}, {}, {}},
                   Write{Write::Kind::kImpressions, {"i2"}, {}, {}, {}}});
    CHECK_EQ(node.Count("RPUSH"), 3);
    std::lock_guard<std::mutex> lock(mutex);
    // One TTL for each list key, outside the transaction, so it runs on any Redis version.
    CHECK_EQ(expires.size(), 2u);
    for (const auto& e : expires) {
        CHECK_EQ(e.size(), 3u);
        CHECK_EQ(e[2], std::to_string(split::runtime::kKeyTtlSeconds));
    }
}

SPLIT_TEST(redis_fake_expire_error_replies_are_logged_and_the_write_still_succeeds) {
    const IgnoreSigpipe guard;
    // The user may write lists but not set TTLs: Redis answers EXPIRE with an error reply.
    std::mutex mutex;
    std::map<int, std::vector<std::string>> queued;
    FakeRedis node([&](int conn, const std::vector<std::string>& cmd) -> FakeRedis::Reply {
        std::lock_guard<std::mutex> lock(mutex);
        if (cmd[0] == "MULTI") {
            queued[conn].clear();
            return {"+OK\r\n"};
        }
        if (cmd[0] == "EXEC") {
            const auto names = queued[conn];
            queued.erase(conn);
            std::string out = "*" + std::to_string(names.size()) + "\r\n";
            for (const auto& name : names) out += name == "TTL" ? ":-2\r\n" : ":1\r\n";
            return {out};
        }
        if (queued.count(conn) > 0) {
            queued[conn].push_back(cmd[0]);
            return {"+QUEUED\r\n"};
        }
        if (cmd[0] == "EXPIRE" && cmd[1].find("events") != std::string::npos) {
            return {"-NOPERM User has no permissions to run the 'expire' command\r\n"};
        }
        return {":1\r\n"};
    });
    std::mutex log_mutex;
    std::vector<std::string> lines;
    Logger logger{[&](LogLevel, const std::string& message) {
        std::lock_guard<std::mutex> lock(log_mutex);
        lines.push_back(message);
    }};
    RedisBackend backend(Local(node.port()), logger);
    backend.write(
        {Write{Write::Kind::kImpressions, {"i0"}, {}, {}, {}}, Write{Write::Kind::kEvents, {"e0"}, {}, {}, {}}});
    CHECK_EQ(node.Count("RPUSH"), 2);
    CHECK_EQ(node.Count("EXPIRE"), 2);
    std::lock_guard<std::mutex> lock(log_mutex);
    int ttl_warnings = 0;
    for (const auto& l : lines) {
        if (l.find("Could not set the TTL of") == std::string::npos) continue;
        ++ttl_warnings;
        CHECK(l.find("SPLITIO.events") != std::string::npos);
        CHECK(l.find("NOPERM") != std::string::npos);
    }
    CHECK_EQ(ttl_warnings, 1);
}

SPLIT_TEST(redis_fake_idle_connection_closed_by_the_server_is_not_reused) {
    const IgnoreSigpipe guard;
    // The server closes connections once idle, here right after PING.
    Transactions transactions;
    FakeRedis node([&](int conn, const std::vector<std::string>& cmd) -> FakeRedis::Reply {
        if (cmd[0] == "PING") return {"+PONG\r\n", true};
        return transactions(conn, cmd);
    });
    auto backend = std::make_shared<RedisBackend>(Local(node.port()));
    backend->Ping();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    auto consumer = ConsumerOver(backend);
    CHECK(consumer->recorder()->RecordEvent(MakeEvent("u1"), 0));
    CHECK_EQ(node.Count("EXEC"), 1);
}
#endif
