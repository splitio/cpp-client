#ifndef SPLIT_SERVER_SIDE_REDIS_CONFIG_HPP_
#define SPLIT_SERVER_SIDE_REDIS_CONFIG_HPP_

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace split {

// Defined at namespace scope, not inside RedisConfig: with libstdc++, Clang evaluates
// std::is_constructible for a nested struct with default member initializers while the enclosing class is still
// incomplete, so std::optional<RedisConfig::Tls>::emplace() did not compile.
//
// TLS (Python redisSsl). Files are PEM. Needs a build with SPLIT_REDIS_TLS. The server
// certificate must chain to a trusted CA and carry the identity of the endpoint being
// connected to: its DNS name or IP address as configured, or as announced by a sentinel
// (the master) or a MOVED reply (a cluster node). Verified TLS needs hiredis 1.5 or newer;
// with an older hiredis the backend refuses to start instead of skipping the identity check.
struct RedisTlsConfig {
    std::optional<std::string> ca_cert_file;
    std::optional<std::string> client_cert_file;
    std::optional<std::string> client_key_file;
    // Sent as SNI, and the identity every endpoint's certificate must carry instead of the
    // endpoint's own host (for example, when nodes are reached by IP address).
    std::optional<std::string> server_name;
    // Skip certificate verification, chain and identity (Python redisSslCertReqs: none).
    bool insecure = false;
};

// The Redis settings behind server_side::Config's set_redis_* setters, which describe each option.
// Redis connection (Python redisHost, redisPort, redisUrl, redisSentinels, redisClusterNodes...).
struct RedisConfig {
    enum class Topology {
        kSingle,
        // `url`: redis:// or rediss://.
        kUrl,
        kSentinel,
        // Every key is prefixed with the hash tag (default {SPLITIO}) so it maps to one slot,
        // as the Go SDK and the Synchronizer do.
        kCluster,
    };
    Topology topology = Topology::kSingle;
    std::string host = "localhost";
    int port = 6379;
    std::string url;
    std::vector<std::pair<std::string, int>> sentinels;
    std::string master_service;
    std::vector<std::pair<std::string, int>> cluster_nodes;
    std::optional<std::string> key_hash_tag;

    int db = 0;
    std::optional<std::string> username;
    std::optional<std::string> password;
    // Keys are stored as `<prefix>.SPLITIO...`.
    std::optional<std::string> prefix;

    using Tls = RedisTlsConfig;
    std::optional<Tls> tls;

    std::chrono::milliseconds connect_timeout{5000};
    // Read and write timeout of every socket operation (TLS handshake and each command). It
    // bounds a single wait, not a whole call: a call may connect, retry and follow MOVED
    // redirections, and shutdown flushes several calls, so there is no overall flush deadline.
    std::chrono::milliseconds socket_timeout{5000};
    // Idle connections kept for reuse.
    std::size_t max_connections = 10;
    // Extra attempts of a failed read, each on a new connection.
    unsigned max_retries = 1;
};

}  // namespace split

#endif
