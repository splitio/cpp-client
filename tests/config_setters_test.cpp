// The public Config is opaque: every option is a setter that writes the settings held inside the library. These
// tests check that each setter reaches its setting, that a default-constructed Config holds the library's defaults,
// that setters chain across the common and product options, and that copies are independent.

#include <chrono>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "check.hpp"
#include "client_side/settings.hpp"
#include "server_side/settings.hpp"
#include "split/client_side/config.hpp"
#include "split/server_side/config.hpp"

using namespace std::chrono_literals;

SPLIT_TEST(config_default_constructed_holds_the_library_defaults) {
    const split::client_side::Config client;
    const auto& c = split::client_side::SettingsOf(client);
    CHECK(c.connection_timeout == 5000ms && !c.read_timeout);
    CHECK(c.streaming_enabled && c.labels_enabled && c.sync_enabled && c.retry_enabled);
    CHECK(!c.features_refresh_rate && !c.segments_refresh_rate && !c.impressions_refresh_rate);
    CHECK(c.metrics_refresh_rate == 3600s && c.events_push_rate == 10s && c.events_first_push_window == 0ms);
    CHECK(c.impressions_bulk_size == 2000 && c.impressions_queue_size == 10000);
    CHECK(c.events_bulk_size == 2000 && c.events_queue_size == 10000);
    CHECK(c.impressions_mode == split::ImpressionsMode::kOptimized && c.user_consent == split::UserConsent::kGranted);
    CHECK(c.flush_timeout == 5s && c.ready_timeout == 10s);
    CHECK(!c.flag_filter && !c.fallback_treatments.global && c.fallback_treatments.by_flag.empty());
    CHECK(!c.proxy && !c.tls.ca_pem && !c.tls.client_identity_pem && c.tls.pinned_public_keys.empty());
    CHECK(!c.logger && !c.log_handler && !c.impression_listener && !c.header_hook);
    CHECK(c.log_level == split::LogLevel::kWarning);
    CHECK_EQ(c.urls.sdk, std::string("https://sdk.split.io/api"));
    CHECK_EQ(c.urls.streaming, std::string("https://streaming.split.io"));
    CHECK(!c.device_cache && c.device_max_response_bytes == 8u * 1024 * 1024);

    const split::server_side::Config server;
    const auto& s = split::server_side::SettingsOf(server);
    CHECK(s.ip_addresses_enabled && !s.machine_name && !s.machine_ip);
    CHECK(s.split_file.empty() && s.segment_directory.empty() && !s.localhost_refresh_enabled);
    CHECK(!s.redis && !s.storage_wrapper && !s.storage_prefix);
    CHECK(s.redis_local_cache_enabled && s.redis_local_cache_ttl == 5s);
}

SPLIT_TEST(config_common_setters_reach_their_settings) {
    int logged = 0;
    int listened = 0;
    split::client_side::Config config;
    config.set_connection_timeout(1500ms)
        .set_read_timeout(2500ms)
        .set_streaming_enabled(false)
        .set_features_refresh_rate(30s)
        .set_segments_refresh_rate(45s)
        .set_metrics_refresh_rate(120s)
        .set_impressions_refresh_rate(90s)
        .set_impressions_bulk_size(11)
        .set_impressions_queue_size(12)
        .set_events_push_rate(20s)
        .set_events_first_push_window(3s)
        .set_events_bulk_size(13)
        .set_events_queue_size(14)
        .set_labels_enabled(false)
        .set_impressions_mode(split::ImpressionsMode::kNone)
        .set_impression_listener([&](const split::ImpressionData&) { ++listened; })
        .set_flag_filter(split::FlagFilter::BySets({"b", "a"}))
        .set_header_hook([] { return std::map<std::string, std::string>{{"x-a", "1"}}; })
        .set_sync_enabled(false)
        .set_retry_enabled(false)
        .set_flush_timeout(700ms)
        .set_ready_timeout(800ms)
        .set_logger([&](split::LogLevel, const std::string&) { ++logged; })
        .set_log_handler([&](const split::LogRecord&) { ++logged; })
        .set_log_level(split::LogLevel::kDebug)
        .set_user_consent(split::UserConsent::kUnknown);

    const auto& c = split::client_side::SettingsOf(config);
    CHECK(c.connection_timeout == 1500ms && c.read_timeout == 2500ms);
    CHECK(!c.streaming_enabled && c.features_refresh_rate == 30s && c.segments_refresh_rate == 45s);
    CHECK(c.metrics_refresh_rate == 120s && c.impressions_refresh_rate == 90s);
    CHECK(c.impressions_bulk_size == 11 && c.impressions_queue_size == 12);
    CHECK(c.events_push_rate == 20s && c.events_first_push_window == 3s);
    CHECK(c.events_bulk_size == 13 && c.events_queue_size == 14);
    CHECK(!c.labels_enabled && c.impressions_mode == split::ImpressionsMode::kNone);
    CHECK(c.flag_filter && (c.flag_filter->sets() == std::vector<std::string>{"b", "a"}));
    CHECK(c.header_hook && c.header_hook().at("x-a") == "1");
    CHECK(!c.sync_enabled && !c.retry_enabled && c.flush_timeout == 700ms && c.ready_timeout == 800ms);
    CHECK(c.user_consent == split::UserConsent::kUnknown);
    CHECK(c.log_level == split::LogLevel::kDebug);
    c.logger(split::LogLevel::kInfo, "m");
    c.log_handler(split::LogRecord{});
    c.impression_listener(split::ImpressionData{});
    CHECK(logged == 2 && listened == 1);
}

SPLIT_TEST(config_fallback_url_proxy_and_tls_setters_reach_their_settings) {
    split::server_side::Config config;
    config.set_fallback_treatment("off")
        .set_flag_fallback_treatment("vip", "on", std::string("{\"a\":1}"))
        .set_flag_fallback_treatment("plain", "on")
        .set_sdk_url("https://sdk.example/api")
        .set_events_url("https://events.example/api")
        .set_auth_url("https://auth.example/api")
        .set_telemetry_url("https://telemetry.example/api")
        .set_streaming_url("https://streaming.example")
        .set_proxy_basic_auth("user", "pass")
        .set_proxy("http://proxy:3128")
        .set_proxy_bearer_token([] { return std::string("token"); })
        .set_tls_ca_pem("CA")
        .set_tls_client_identity_pem("ID")
        .set_tls_pinned_public_keys("sdk.example", {"sha256//AAAA"});

    const auto& s = split::server_side::SettingsOf(config);
    CHECK(s.fallback_treatments.global && s.fallback_treatments.global->treatment == "off");
    CHECK(!s.fallback_treatments.global->config);
    CHECK_EQ(s.fallback_treatments.by_flag.at("vip").treatment, std::string("on"));
    CHECK(s.fallback_treatments.by_flag.at("vip").config == std::optional<std::string>("{\"a\":1}"));
    CHECK(!s.fallback_treatments.by_flag.at("plain").config);
    CHECK_EQ(s.urls.sdk, std::string("https://sdk.example/api"));
    CHECK_EQ(s.urls.events, std::string("https://events.example/api"));
    CHECK_EQ(s.urls.auth, std::string("https://auth.example/api"));
    CHECK_EQ(s.urls.telemetry, std::string("https://telemetry.example/api"));
    CHECK_EQ(s.urls.streaming, std::string("https://streaming.example"));
    // The proxy credentials set before the URL are kept.
    CHECK(s.proxy && s.proxy->url == "http://proxy:3128");
    CHECK(s.proxy->basic_auth == std::make_optional(std::make_pair(std::string("user"), std::string("pass"))));
    CHECK(s.proxy->bearer_token && s.proxy->bearer_token() == "token");
    CHECK(s.tls.ca_pem == std::optional<std::string>("CA") &&
          s.tls.client_identity_pem == std::optional<std::string>("ID"));
    CHECK((s.tls.pinned_public_keys.at("sdk.example") == std::vector<std::string>{"sha256//AAAA"}));

    // A Split Proxy base sets every service URL at once.
    config.set_split_proxy("http://127.0.0.1:9");
    CHECK_EQ(s.urls.sdk.rfind("http://127.0.0.1:9", 0), 0u);
    CHECK_EQ(s.urls.events.rfind("http://127.0.0.1:9", 0), 0u);
    CHECK_EQ(s.urls.streaming.rfind("http://127.0.0.1:9", 0), 0u);
}

SPLIT_TEST(config_client_side_device_setters_reach_their_settings) {
    split::client_side::Config config;
    config.set_device_cache_expiration(48h);  // turns the cache on with the other fields at their defaults
    CHECK(split::client_side::SettingsOf(config).device_cache);
    config.set_device_cache_directory("/tmp/cache")
        .set_device_cache_clear_on_init(true)
        .set_device_cache_prefix("p")
        .set_device_max_response_bytes(1024)
        .set_ready_timeout(1s);  // a common setter after a product one still returns client_side::Config&
    const auto& c = split::client_side::SettingsOf(config);
    CHECK_EQ(c.device_cache->directory, std::string("/tmp/cache"));
    CHECK(c.device_cache->expiration == 48h && c.device_cache->clear_on_init);
    CHECK_EQ(c.device_cache->prefix, std::string("p"));
    CHECK(c.device_max_response_bytes == 1024 && c.ready_timeout == 1s);
}

SPLIT_TEST(config_server_side_setters_reach_their_settings) {
    split::server_side::Config config;
    config.set_ip_addresses_enabled(false)
        .set_machine_name("host")
        .set_machine_ip("10.0.0.1")
        .set_split_file("/tmp/flags.yaml")
        .set_segment_directory("/tmp/segments")
        .set_localhost_refresh_enabled(true)
        .set_storage_prefix("sp")
        .set_redis_local_cache_enabled(false)
        .set_redis_local_cache_ttl(2s);
    const auto& s = split::server_side::SettingsOf(config);
    CHECK(!s.ip_addresses_enabled && s.machine_name == std::optional<std::string>("host"));
    CHECK(s.machine_ip == std::optional<std::string>("10.0.0.1"));
    CHECK_EQ(s.split_file, std::string("/tmp/flags.yaml"));
    CHECK_EQ(s.segment_directory, std::string("/tmp/segments"));
    CHECK(s.localhost_refresh_enabled && s.storage_prefix == std::optional<std::string>("sp"));
    CHECK(!s.redis_local_cache_enabled && s.redis_local_cache_ttl == 2s);
    // The local cache setters alone do not turn Redis on.
    CHECK(!s.redis);
}

SPLIT_TEST(config_redis_setters_reach_their_settings_and_the_last_topology_wins) {
    split::server_side::Config config;
    config.set_redis_host("redis.local")
        .set_redis_port(6380)
        .set_redis_db(2)
        .set_redis_username("u")
        .set_redis_password("p")
        .set_redis_prefix("pre")
        .set_redis_key_hash_tag("{T}")
        .set_redis_master_service("mymaster")
        .set_redis_connect_timeout(100ms)
        .set_redis_socket_timeout(200ms)
        .set_redis_max_connections(3)
        .set_redis_max_retries(4);
    const auto& s = split::server_side::SettingsOf(config);
    CHECK(s.redis && s.redis->topology == split::RedisConfig::Topology::kSingle);
    CHECK_EQ(s.redis->host, std::string("redis.local"));
    CHECK(s.redis->port == 6380 && s.redis->db == 2);
    CHECK(s.redis->username == std::optional<std::string>("u") && s.redis->password == std::optional<std::string>("p"));
    CHECK(s.redis->prefix == std::optional<std::string>("pre"));
    CHECK(s.redis->key_hash_tag == std::optional<std::string>("{T}"));
    CHECK_EQ(s.redis->master_service, std::string("mymaster"));
    CHECK(s.redis->connect_timeout == 100ms && s.redis->socket_timeout == 200ms);
    CHECK(s.redis->max_connections == 3 && s.redis->max_retries == 4);
    CHECK(!s.redis->tls);

    config.set_redis_url("rediss://r:6379");
    CHECK(s.redis->topology == split::RedisConfig::Topology::kUrl && s.redis->url == "rediss://r:6379");
    config.set_redis_sentinels({{"s1", 26379}});
    CHECK(s.redis->topology == split::RedisConfig::Topology::kSentinel && s.redis->sentinels.size() == 1);
    config.set_redis_cluster_nodes({{"n1", 7000}, {"n2", 7001}});
    CHECK(s.redis->topology == split::RedisConfig::Topology::kCluster && s.redis->cluster_nodes.size() == 2);

    config.set_redis_tls_ca_cert_file("ca.pem")
        .set_redis_tls_client_cert_file("cert.pem")
        .set_redis_tls_client_key_file("key.pem")
        .set_redis_tls_server_name("redis.example")
        .set_redis_tls_insecure(true);
    CHECK(s.redis->tls && s.redis->tls->ca_cert_file == std::optional<std::string>("ca.pem"));
    CHECK(s.redis->tls->client_cert_file == std::optional<std::string>("cert.pem"));
    CHECK(s.redis->tls->client_key_file == std::optional<std::string>("key.pem"));
    CHECK(s.redis->tls->server_name == std::optional<std::string>("redis.example") && s.redis->tls->insecure);
}

SPLIT_TEST(config_copies_are_independent_and_a_moved_from_config_stays_usable) {
    split::client_side::Config original;
    original.set_ready_timeout(1s).set_device_cache_directory("/a");
    split::client_side::Config copy = original;
    copy.set_ready_timeout(2s).set_device_cache_directory("/b");
    CHECK(split::client_side::SettingsOf(original).ready_timeout == 1s);
    CHECK_EQ(split::client_side::SettingsOf(original).device_cache->directory, std::string("/a"));
    CHECK(split::client_side::SettingsOf(copy).ready_timeout == 2s);
    CHECK_EQ(split::client_side::SettingsOf(copy).device_cache->directory, std::string("/b"));

    split::client_side::Config assigned;
    assigned = original;
    CHECK(split::client_side::SettingsOf(assigned).ready_timeout == 1s);
    CHECK(split::client_side::SettingsOf(assigned).device_cache);

    // Config has no move operations, so a move copies and the source keeps its settings.
    split::client_side::Config moved = std::move(original);
    CHECK(split::client_side::SettingsOf(moved).ready_timeout == 1s);
    original.set_ready_timeout(3s);  // NOLINT(bugprone-use-after-move): a moved-from Config is still valid
    CHECK(split::client_side::SettingsOf(original).ready_timeout == 3s);

    // The product settings survive a copy through the common base.
    split::server_side::Config server;
    server.set_machine_name("h");
    const split::server_side::Config server_copy(server);
    CHECK(split::server_side::SettingsOf(server_copy).machine_name == std::optional<std::string>("h"));
}
