#include "split/server_side/config.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "sdk/basic_config_impl.hpp"
#include "server_side/settings.hpp"

namespace split {

template class BasicConfig<server_side::Config>;

namespace server_side {

namespace {

Settings& Own(CommonSettings& settings) { return static_cast<Settings&>(settings); }

RedisConfig& Redis(CommonSettings& settings) {
    auto& redis = Own(settings).redis;
    if (!redis) redis.emplace();
    return *redis;
}

RedisConfig::Tls& RedisTls(CommonSettings& settings) {
    auto& tls = Redis(settings).tls;
    if (!tls) tls.emplace();
    return *tls;
}

}  // namespace

Config::Config() : BasicConfig(std::make_unique<Settings>()) {}

Config::Config(std::unique_ptr<CommonSettings> settings) : BasicConfig(std::move(settings)) {}

Config& Config::set_ip_addresses_enabled(bool enabled) {
    Own(settings()).ip_addresses_enabled = enabled;
    return *this;
}

Config& Config::set_machine_name(std::string name) {
    Own(settings()).machine_name = std::move(name);
    return *this;
}

Config& Config::set_machine_ip(std::string ip) {
    Own(settings()).machine_ip = std::move(ip);
    return *this;
}

Config& Config::set_split_file(std::string path) {
    Own(settings()).split_file = std::move(path);
    return *this;
}

Config& Config::set_segment_directory(std::string path) {
    Own(settings()).segment_directory = std::move(path);
    return *this;
}

Config& Config::set_localhost_refresh_enabled(bool enabled) {
    Own(settings()).localhost_refresh_enabled = enabled;
    return *this;
}

Config& Config::set_redis_host(std::string host) {
    Redis(settings()).host = std::move(host);
    return *this;
}

Config& Config::set_redis_port(int port) {
    Redis(settings()).port = port;
    return *this;
}

Config& Config::set_redis_url(std::string url) {
    auto& redis = Redis(settings());
    redis.topology = RedisConfig::Topology::kUrl;
    redis.url = std::move(url);
    return *this;
}

Config& Config::set_redis_sentinels(std::vector<std::pair<std::string, int>> sentinels) {
    auto& redis = Redis(settings());
    redis.topology = RedisConfig::Topology::kSentinel;
    redis.sentinels = std::move(sentinels);
    return *this;
}

Config& Config::set_redis_master_service(std::string name) {
    Redis(settings()).master_service = std::move(name);
    return *this;
}

Config& Config::set_redis_cluster_nodes(std::vector<std::pair<std::string, int>> nodes) {
    auto& redis = Redis(settings());
    redis.topology = RedisConfig::Topology::kCluster;
    redis.cluster_nodes = std::move(nodes);
    return *this;
}

Config& Config::set_redis_key_hash_tag(std::string tag) {
    Redis(settings()).key_hash_tag = std::move(tag);
    return *this;
}

Config& Config::set_redis_db(int db) {
    Redis(settings()).db = db;
    return *this;
}

Config& Config::set_redis_username(std::string username) {
    Redis(settings()).username = std::move(username);
    return *this;
}

Config& Config::set_redis_password(std::string password) {
    Redis(settings()).password = std::move(password);
    return *this;
}

Config& Config::set_redis_prefix(std::string prefix) {
    Redis(settings()).prefix = std::move(prefix);
    return *this;
}

Config& Config::set_redis_tls_ca_cert_file(std::string path) {
    RedisTls(settings()).ca_cert_file = std::move(path);
    return *this;
}

Config& Config::set_redis_tls_client_cert_file(std::string path) {
    RedisTls(settings()).client_cert_file = std::move(path);
    return *this;
}

Config& Config::set_redis_tls_client_key_file(std::string path) {
    RedisTls(settings()).client_key_file = std::move(path);
    return *this;
}

Config& Config::set_redis_tls_server_name(std::string name) {
    RedisTls(settings()).server_name = std::move(name);
    return *this;
}

Config& Config::set_redis_tls_insecure(bool insecure) {
    RedisTls(settings()).insecure = insecure;
    return *this;
}

Config& Config::set_redis_connect_timeout(std::chrono::milliseconds timeout) {
    Redis(settings()).connect_timeout = timeout;
    return *this;
}

Config& Config::set_redis_socket_timeout(std::chrono::milliseconds timeout) {
    Redis(settings()).socket_timeout = timeout;
    return *this;
}

Config& Config::set_redis_max_connections(std::size_t connections) {
    Redis(settings()).max_connections = connections;
    return *this;
}

Config& Config::set_redis_max_retries(unsigned retries) {
    Redis(settings()).max_retries = retries;
    return *this;
}

Config& Config::set_storage_wrapper(std::shared_ptr<StorageWrapper> wrapper) {
    Own(settings()).storage_wrapper = std::move(wrapper);
    return *this;
}

Config& Config::set_storage_prefix(std::string prefix) {
    Own(settings()).storage_prefix = std::move(prefix);
    return *this;
}

Config& Config::set_redis_local_cache_enabled(bool enabled) {
    Own(settings()).redis_local_cache_enabled = enabled;
    return *this;
}

Config& Config::set_redis_local_cache_ttl(std::chrono::milliseconds ttl) {
    Own(settings()).redis_local_cache_ttl = ttl;
    return *this;
}

}  // namespace server_side

}  // namespace split
