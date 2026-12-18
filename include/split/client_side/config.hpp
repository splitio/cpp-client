#ifndef SPLIT_CLIENT_SIDE_CONFIG_HPP_
#define SPLIT_CLIENT_SIDE_CONFIG_HPP_

#include <chrono>
#include <cstddef>
#include <memory>
#include <string>

#include "split/config.hpp"

namespace split::client_side {

// The client-side configuration: every option in `split::BasicConfig`, plus the ones only a client-side factory has
// (the persistent cache, the response size limit). It has no localhost file, Redis or storage wrapper, and no host
// name or IP, which a device does not send. Build one with `Config{}` and call the setters you need.
class Config final : public BasicConfig<Config> {
public:
    Config();

    // Keep the synchronized definitions on disk in `directory` so the next start can evaluate at once, from data
    // that may be stale, while synchronization runs (the kSdkReadyFromCache event). Off by default; calling any
    // set_device_cache_* setter turns it on, and the directory is then required. The directory is created when
    // missing and must be private to the application: the file holds the targeting rules (never the SDK key,
    // device key, impressions or events), and is written with owner-only permissions.
    Config& set_device_cache_directory(std::string directory);
    // Cached data older than this is ignored. The default is 10 days; values below 1 day count as 1 day (as in
    // the Harness mobile SDKs).
    Config& set_device_cache_expiration(std::chrono::hours expiration);
    // Discard the cache at start, at most once per 24 hours. Off by default.
    Config& set_device_cache_clear_on_init(bool clear);
    // Prefix of the file name, to keep several factories in one directory apart.
    Config& set_device_cache_prefix(std::string prefix);
    // Largest accepted HTTP response body, in bytes. 0 is invalid. The default is 8 MiB.
    Config& set_device_max_response_bytes(std::size_t bytes);

private:
    friend struct split::detail::ConfigAccess;
    explicit Config(std::unique_ptr<CommonSettings> settings);
};

}  // namespace split::client_side

namespace split {
extern template class BasicConfig<client_side::Config>;
}  // namespace split

#endif
