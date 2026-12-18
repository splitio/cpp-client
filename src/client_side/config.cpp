#include "split/client_side/config.hpp"

#include <memory>
#include <string>
#include <utility>

#include "client_side/settings.hpp"
#include "sdk/basic_config_impl.hpp"

namespace split {

template class BasicConfig<client_side::Config>;

namespace client_side {

namespace {

Settings::DeviceCacheConfig& DeviceCache(Settings& settings) {
    if (!settings.device_cache) settings.device_cache.emplace();
    return *settings.device_cache;
}

}  // namespace

Config::Config() : BasicConfig(std::make_unique<Settings>()) {}

Config::Config(std::unique_ptr<CommonSettings> settings) : BasicConfig(std::move(settings)) {}

Config& Config::set_device_cache_directory(std::string directory) {
    DeviceCache(static_cast<Settings&>(settings())).directory = std::move(directory);
    return *this;
}

Config& Config::set_device_cache_expiration(std::chrono::hours expiration) {
    DeviceCache(static_cast<Settings&>(settings())).expiration = expiration;
    return *this;
}

Config& Config::set_device_cache_clear_on_init(bool clear) {
    DeviceCache(static_cast<Settings&>(settings())).clear_on_init = clear;
    return *this;
}

Config& Config::set_device_cache_prefix(std::string prefix) {
    DeviceCache(static_cast<Settings&>(settings())).prefix = std::move(prefix);
    return *this;
}

Config& Config::set_device_max_response_bytes(std::size_t bytes) {
    static_cast<Settings&>(settings()).device_max_response_bytes = bytes;
    return *this;
}

}  // namespace client_side

}  // namespace split
