#ifndef SPLIT_SERVER_SIDE_STORAGE_HPP_
#define SPLIT_SERVER_SIDE_STORAGE_HPP_

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace split {

// Consumer mode: flags, segments and rule-based segments are read from a store that the Split
// Synchronizer fills, and impressions, events, counts, unique keys and telemetry are written
// back for it to deliver. Set Config::redis or Config::storage_wrapper to use it.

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

    // TLS (Python redisSsl). Files are PEM. Needs a build with SPLIT_REDIS_TLS. The server
    // certificate must chain to a trusted CA and carry the identity of the endpoint being
    // connected to: its DNS name or IP address as configured, or as announced by a sentinel
    // (the master) or a MOVED reply (a cluster node). Verified TLS needs hiredis 1.5 or newer;
    // with an older hiredis the backend refuses to start instead of skipping the identity check.
    struct Tls {
        std::optional<std::string> ca_cert_file;
        std::optional<std::string> client_cert_file;
        std::optional<std::string> client_key_file;
        // Sent as SNI, and the identity every endpoint's certificate must carry instead of the
        // endpoint's own host (for example, when nodes are reached by IP address).
        std::optional<std::string> server_name;
        // Skip certificate verification, chain and identity (Python redisSslCertReqs: none).
        bool insecure = false;
    };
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

// A user-supplied store (Python storageType: pluggable, with a storage wrapper). Keys follow
// Python's pluggable layout. Values are the stored text: flag and rule-based segment
// definitions are JSON objects, flag sets JSON arrays of flag names. Every method may throw;
// the SDK treats an exception as a failed read or write that did not take effect. Called from
// any thread.
//
// The SDK writes a batch (for example impressions and their latency, or several impression
// counts) one call at a time. A batch whose first call throws is retried once. A batch that
// fails after an earlier call succeeded is not retried, so nothing is stored twice; the part not
// yet stored is dropped. A write that can throw after taking effect (for example a timeout) may
// still be stored twice when it is the first call of a batch. Delivery is not exactly once.
class StorageWrapper {
public:
    virtual ~StorageWrapper() = default;
    virtual std::optional<std::string> Get(const std::string& key) = 0;
    // Values for `keys`, in order; nullopt for missing ones.
    virtual std::vector<std::optional<std::string>> GetMany(const std::vector<std::string>& keys) = 0;
    virtual std::vector<std::string> GetKeysByPrefix(const std::string& prefix) = 0;
    // Whether the set at `key` contains `item`.
    virtual bool ItemContains(const std::string& key, const std::string& item) = 0;
    // Stores `value` at `key`, replacing any earlier value.
    virtual void Set(const std::string& key, const std::string& value) = 0;
    // Appends to the list at `key`; returns its new length.
    virtual std::int64_t PushItems(const std::string& key, const std::vector<std::string>& items) = 0;
    // Adds `delta` to the counter at `key`; returns the new value.
    virtual std::int64_t Increment(const std::string& key, std::int64_t delta) = 0;
    // Makes `key` expire after `ttl_seconds`.
    virtual void Expire(const std::string& key, std::int64_t ttl_seconds) = 0;
    // Health check; the default reads a key.
    virtual void Ping() { Get("SPLITIO.splits.till"); }
};

}  // namespace split

#endif
