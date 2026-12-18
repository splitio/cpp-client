#ifndef SPLIT_SERVER_SIDE_REDIS_HPP_
#define SPLIT_SERVER_SIDE_REDIS_HPP_

#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "server_side/consumer.hpp"
#include "server_side/redis_config.hpp"
#include "split/server_side/storage.hpp"

namespace split::runtime {

// Redis consumer backend on hiredis, ported from `consumer/redis.rs` (Python
// `storage/adapters/redis.py`, go-split-commons `storage/redis`): single node, URL, Sentinel and
// Cluster, with optional TLS. Keys are `<prefix>.SPLITIO...`; in Cluster mode the key hash tag
// goes in front so every key maps to one slot, and requests follow MOVED redirections to the
// node that owns it, and ASK redirections (one request, preceded by ASKING) while it migrates.
//
// Each batch of writes runs in one MULTI/EXEC transaction, so it is stored completely or not at
// all (on Cluster too: every key is in one slot). Reads are retried on a fresh connection up to
// max_retries times; writes are not retried here. The recorder retries a batch once only when it
// was certainly not stored (no connection, rejected or discarded transaction); a lost reply after
// the transaction was sent, or an error inside an executed one, is UncertainWriteError.
//
// A READONLY reply (a Sentinel master that became a replica) drops the pooled connections, so
// the next request asks the sentinels for the master again.

inline constexpr const char* kDefaultKeyHashTag = "{SPLITIO}";

// A Redis reply, copied out of hiredis.
struct RedisReply {
    enum class Type { kNil, kString, kInteger, kArray, kStatus, kError };
    Type type = Type::kNil;
    std::string str;
    long long integer = 0;
    std::vector<RedisReply> elements;
};

using RedisCommand = std::vector<std::string>;

class RedisBackend : public ConsumerBackend {
public:
    // Validates the configuration; connections open on first use. Throws StoreError.
    RedisBackend(const RedisConfig& config, Logger logger = {});
    ~RedisBackend() override;

    // The full key, <prefix>.<key>.
    std::string key(const std::string& k) const;

    const char* StorageType() const override { return "redis"; }
    std::vector<std::optional<core::Flag>> Flags(const std::vector<std::string>& names) override;
    std::vector<std::optional<core::RuleBasedSegment>> RuleBasedSegments(
        const std::vector<std::string>& names) override;
    std::vector<bool> SegmentMemberships(const std::vector<std::string>& segments, const std::string& key) override;
    std::vector<std::string> FlagSetMembers(const std::vector<std::string>& sets) override;
    std::int64_t TrafficTypeCount(const std::string& traffic_type) override;
    std::vector<std::string> FlagNames() override;
    void write(const std::vector<Write>& writes) override;
    void Ping() override;

    // Runs commands in one round trip and returns one reply per command. Throws StoreError.
    // With retry false the commands are never sent twice, and a failure after they may have
    // reached the server throws UncertainWriteError.
    std::vector<RedisReply> Pipeline(const std::vector<RedisCommand>& commands, bool retry);

    struct Conn;

private:
    std::unique_ptr<Conn> Open();
    std::unique_ptr<Conn> ConnectTo(const std::string& host, int port);
    // AUTH and SELECT on a new connection.
    void Prepare(Conn& conn);
    std::unique_ptr<Conn> Pooled();
    void PutBack(std::unique_ptr<Conn> conn);

    RedisConfig config_;
    Logger logger_;
    std::string prefix_;
    std::string host_;
    int port_ = 0;
    bool url_tls_ = false;
    std::optional<std::string> url_username_;
    std::optional<std::string> url_password_;
    int url_db_ = 0;
    struct Tls;
    std::unique_ptr<Tls> tls_;
    std::mutex mutex_;
    std::vector<std::unique_ptr<Conn>> idle_;
    // Cluster: the node that owns the hash tag slot, once a MOVED reply named it.
    std::optional<std::pair<std::string, int>> owner_;
};

// Parses redis://[user[:password]@]host[:port][/db] and rediss://. Throws StoreError.
struct RedisUrl {
    bool tls = false;
    std::string host;
    int port = 6379;
    std::optional<std::string> username;
    std::optional<std::string> password;
    int db = 0;
};
RedisUrl ParseRedisUrl(const std::string& url);

// Whether this build's hiredis checks the server certificate identity (hiredis 1.5 verify_name).
// Without it, verified TLS is refused rather than accepting any certificate from a trusted CA.
bool RedisTlsVerifiesIdentity();

}  // namespace split::runtime

#endif
