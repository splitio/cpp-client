#ifndef SPLIT_SERVER_SIDE_SETTINGS_HPP_
#define SPLIT_SERVER_SIDE_SETTINGS_HPP_

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "sdk/config_access.hpp"
#include "sdk/settings.hpp"
#include "split/server_side/config.hpp"
#include "server_side/redis_config.hpp"
#include "split/server_side/storage.hpp"

namespace split::server_side {

// The server-side settings behind split::server_side::Config: the common settings plus this product's own.
struct Settings : CommonSettings {
    std::unique_ptr<CommonSettings> Clone() const override { return std::make_unique<Settings>(*this); }

    // Server-side only (`IPAddressesEnabled`). When false, machine name and IP are neither sent (the
    // SplitSDKMachineIP and SplitSDKMachineName headers, the consumer-mode metadata) nor put in impressions;
    // both read "NA". A client_side::SplitFactory has no such setting and never detects or sends a host name or IP
    // address, since an address identifies a person on a device.
    bool ip_addresses_enabled = true;
    std::optional<std::string> machine_name;
    std::optional<std::string> machine_ip;
    // Localhost definitions file (`splitFile`, `~/.split`) and segment directory
    // (`segmentDirectory`, `~`). Empty means the defaults.
    std::string split_file;
    std::string segment_directory;
    // Re-read localhost JSON definitions periodically (`localhostRefreshEnabled`).
    bool localhost_refresh_enabled = false;
    // Consumer mode over Redis, filled by the Split Synchronizer. Not used with the localhost key.
    std::optional<RedisConfig> redis;
    // Consumer mode over a user-supplied store (storageType: pluggable), with an optional key
    // prefix (storagePrefix). Set either this or redis.
    std::shared_ptr<StorageWrapper> storage_wrapper;
    std::optional<std::string> storage_prefix;
    // Cache Redis flag and traffic type reads (redisLocalCacheEnabled, redisLocalCacheTTL).
    bool redis_local_cache_enabled = true;
    Millis redis_local_cache_ttl{5000};
};

// The settings a Config points to.
inline const Settings& SettingsOf(const Config& config) noexcept {
    return static_cast<const Settings&>(split::detail::ConfigAccess::Settings(config));
}

// A Config holding `settings`.
inline Config MakeConfig(Settings settings) {
    return split::detail::ConfigAccess::Make<Config>(std::move(settings));
}

}  // namespace split::server_side

#endif
