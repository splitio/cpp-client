#ifndef SPLIT_CLIENT_SIDE_SETTINGS_HPP_
#define SPLIT_CLIENT_SIDE_SETTINGS_HPP_

#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "sdk/config_access.hpp"
#include "sdk/settings.hpp"
#include "split/client_side/config.hpp"

namespace split::client_side {

// The client-side settings behind split::client_side::Config: the common settings plus this product's own.
struct Settings : CommonSettings {
    std::unique_ptr<CommonSettings> Clone() const override { return std::make_unique<Settings>(*this); }

    // Client-side mode: keep the synchronized definitions on disk so the next start can evaluate
    // at once, from data that may be stale, while synchronization runs (the kSdkReadyFromCache
    // event).
    struct DeviceCacheConfig {
        // Directory for the cache file. Created when missing. Must be private to the
        // application: the file holds the targeting rules (never the SDK key, device key,
        // impressions or events), and is written with owner-only permissions.
        std::string directory;
        // Cached data older than this is ignored. Default 10 days; values below 1 day count
        // as 1 day (as in the Harness mobile SDKs).
        std::chrono::hours expiration{240};
        // Discard the cache at start, at most once per 24 hours.
        bool clear_on_init = false;
        // Prefix of the file name, to keep several factories in one directory apart.
        std::string prefix;
    };
    std::optional<DeviceCacheConfig> device_cache;
    // Largest accepted HTTP response body, in bytes. 0 is invalid.
    std::size_t device_max_response_bytes = 8 * 1024 * 1024;
};

// The settings a Config points to.
inline const Settings& SettingsOf(const Config& config) noexcept {
    return static_cast<const Settings&>(split::detail::ConfigAccess::Settings(config));
}

// A Config holding `settings`.
inline Config MakeConfig(Settings settings) {
    return split::detail::ConfigAccess::Make<Config>(std::move(settings));
}

}  // namespace split::client_side

#endif
