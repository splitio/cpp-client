#ifndef SPLIT_SERVER_SIDE_CONFIG_HPP_
#define SPLIT_SERVER_SIDE_CONFIG_HPP_

#include <chrono>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "split/config.hpp"
#include "split/server_side/storage.hpp"

namespace split::server_side {

// The server-side configuration: every option in `split::BasicConfig`, plus the ones only a server-side factory has
// (localhost files, Redis and pluggable consumer modes, the host's name and IP). Build one with `Config{}` and call
// the setters you need.
class Config final : public BasicConfig<Config> {
public:
    Config();

    // `IPAddressesEnabled`. When false, machine name and IP are neither sent (the SplitSDKMachineIP and
    // SplitSDKMachineName headers, the consumer-mode metadata) nor put in impressions; both read "NA". On by default.
    // A client_side::SplitFactory has no such setting and never detects or sends a host name or IP address, since
    // an address identifies a person on a device.
    Config& set_ip_addresses_enabled(bool enabled);
    // The machine name and IP to report instead of the detected ones.
    Config& set_machine_name(std::string name);
    Config& set_machine_ip(std::string ip);
    // Localhost definitions file (`splitFile`; the default is `~/.split`) and segment directory (`segmentDirectory`;
    // the default is `~`).
    Config& set_split_file(std::string path);
    Config& set_segment_directory(std::string path);
    // Re-read localhost JSON definitions periodically (`localhostRefreshEnabled`). Off by default.
    Config& set_localhost_refresh_enabled(bool enabled);

    // Consumer mode over Redis, filled by the Split Synchronizer (Python redisHost, redisPort, redisUrl,
    // redisSentinels, redisClusterNodes...). Calling any set_redis_* setter other than the local cache ones turns it
    // on; it is not used with the localhost key. The topology is a single host (localhost:6379 by default) unless
    // set_redis_url, set_redis_sentinels or set_redis_cluster_nodes chooses another; the last of those called wins.
    Config& set_redis_host(std::string host);
    Config& set_redis_port(int port);
    // A redis:// or rediss:// URL.
    Config& set_redis_url(std::string url);
    // Sentinels as host and port, and the master's service name.
    Config& set_redis_sentinels(std::vector<std::pair<std::string, int>> sentinels);
    Config& set_redis_master_service(std::string name);
    // Cluster nodes as host and port. Every key is prefixed with the hash tag (default {SPLITIO}) so it maps to one
    // slot, as the Go SDK and the Synchronizer do.
    Config& set_redis_cluster_nodes(std::vector<std::pair<std::string, int>> nodes);
    Config& set_redis_key_hash_tag(std::string tag);
    // Database number (default 0) and credentials.
    Config& set_redis_db(int db);
    Config& set_redis_username(std::string username);
    Config& set_redis_password(std::string password);
    // Keys are stored as `<prefix>.SPLITIO...`.
    Config& set_redis_prefix(std::string prefix);
    // TLS (Python redisSsl), turned on by any set_redis_tls_* setter. Files are PEM. Needs a build with
    // SPLIT_REDIS_TLS. The server certificate must chain to a trusted CA and carry the identity of the endpoint being
    // connected to: its DNS name or IP address as configured, or as announced by a sentinel (the master) or a MOVED
    // reply (a cluster node). Verified TLS needs hiredis 1.5 or newer; with an older hiredis the backend refuses to
    // start instead of skipping the identity check.
    Config& set_redis_tls_ca_cert_file(std::string path);
    Config& set_redis_tls_client_cert_file(std::string path);
    Config& set_redis_tls_client_key_file(std::string path);
    // Sent as SNI, and the identity every endpoint's certificate must carry instead of the endpoint's own host (for
    // example, when nodes are reached by IP address).
    Config& set_redis_tls_server_name(std::string name);
    // Skip certificate verification, chain and identity (Python redisSslCertReqs: none). Off by default.
    Config& set_redis_tls_insecure(bool insecure);
    // Connect timeout (default 5 s) and the read and write timeout of every socket operation (default 5 s; the TLS
    // handshake and each command). The socket timeout bounds a single wait, not a whole call: a call may connect,
    // retry and follow MOVED redirections, and shutdown flushes several calls, so there is no overall flush deadline.
    Config& set_redis_connect_timeout(std::chrono::milliseconds timeout);
    Config& set_redis_socket_timeout(std::chrono::milliseconds timeout);
    // Idle connections kept for reuse (default 10).
    Config& set_redis_max_connections(std::size_t connections);
    // Extra attempts of a failed read, each on a new connection (default 1).
    Config& set_redis_max_retries(unsigned retries);

    // Consumer mode over a user-supplied store (storageType: pluggable), with an optional key prefix
    // (storagePrefix). Use either this or Redis.
    Config& set_storage_wrapper(std::shared_ptr<StorageWrapper> wrapper);
    Config& set_storage_prefix(std::string prefix);
    // Cache Redis flag and traffic type reads (redisLocalCacheEnabled, on by default; redisLocalCacheTTL, 5 s by
    // default).
    Config& set_redis_local_cache_enabled(bool enabled);
    Config& set_redis_local_cache_ttl(std::chrono::milliseconds ttl);

private:
    friend struct split::detail::ConfigAccess;
    explicit Config(std::unique_ptr<CommonSettings> settings);
};

}  // namespace split::server_side

namespace split {
extern template class BasicConfig<server_side::Config>;
}  // namespace split

#endif
