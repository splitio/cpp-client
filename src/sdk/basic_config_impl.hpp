#ifndef SPLIT_SDK_BASIC_CONFIG_IMPL_HPP_
#define SPLIT_SDK_BASIC_CONFIG_IMPL_HPP_

// The definitions of BasicConfig's setters. Each product's library includes this once and instantiates
// BasicConfig<its Config> explicitly, so the setters are compiled into the library, never into the application.

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "sdk/settings.hpp"
#include "split/config.hpp"

namespace split {

template <class Self>
BasicConfig<Self>::BasicConfig(std::unique_ptr<CommonSettings> settings) : CommonConfig(std::move(settings)) {}

#define SPLIT_CONFIG_SETTER(name, type, field)        \
    template <class Self>                             \
    Self& BasicConfig<Self>::set_##name(type value) { \
        settings().field = std::move(value);          \
        return self();                                \
    }

SPLIT_CONFIG_SETTER(connection_timeout, std::chrono::milliseconds, connection_timeout)
SPLIT_CONFIG_SETTER(read_timeout, std::chrono::milliseconds, read_timeout)
SPLIT_CONFIG_SETTER(streaming_enabled, bool, streaming_enabled)
SPLIT_CONFIG_SETTER(features_refresh_rate, std::chrono::milliseconds, features_refresh_rate)
SPLIT_CONFIG_SETTER(segments_refresh_rate, std::chrono::milliseconds, segments_refresh_rate)
SPLIT_CONFIG_SETTER(metrics_refresh_rate, std::chrono::milliseconds, metrics_refresh_rate)
SPLIT_CONFIG_SETTER(impressions_refresh_rate, std::chrono::milliseconds, impressions_refresh_rate)
SPLIT_CONFIG_SETTER(impressions_bulk_size, std::size_t, impressions_bulk_size)
SPLIT_CONFIG_SETTER(impressions_queue_size, std::size_t, impressions_queue_size)
SPLIT_CONFIG_SETTER(events_push_rate, std::chrono::milliseconds, events_push_rate)
SPLIT_CONFIG_SETTER(events_first_push_window, std::chrono::milliseconds, events_first_push_window)
SPLIT_CONFIG_SETTER(events_bulk_size, std::size_t, events_bulk_size)
SPLIT_CONFIG_SETTER(events_queue_size, std::size_t, events_queue_size)
SPLIT_CONFIG_SETTER(labels_enabled, bool, labels_enabled)
SPLIT_CONFIG_SETTER(impressions_mode, ImpressionsMode, impressions_mode)
SPLIT_CONFIG_SETTER(impression_listener, ImpressionListener, impression_listener)
SPLIT_CONFIG_SETTER(flag_filter, FlagFilter, flag_filter)
SPLIT_CONFIG_SETTER(sdk_url, std::string, urls.sdk)
SPLIT_CONFIG_SETTER(events_url, std::string, urls.events)
SPLIT_CONFIG_SETTER(auth_url, std::string, urls.auth)
SPLIT_CONFIG_SETTER(telemetry_url, std::string, urls.telemetry)
SPLIT_CONFIG_SETTER(streaming_url, std::string, urls.streaming)
SPLIT_CONFIG_SETTER(tls_ca_pem, std::string, tls.ca_pem)
SPLIT_CONFIG_SETTER(tls_client_identity_pem, std::string, tls.client_identity_pem)
SPLIT_CONFIG_SETTER(sync_enabled, bool, sync_enabled)
SPLIT_CONFIG_SETTER(retry_enabled, bool, retry_enabled)
SPLIT_CONFIG_SETTER(flush_timeout, std::chrono::milliseconds, flush_timeout)
SPLIT_CONFIG_SETTER(ready_timeout, std::chrono::milliseconds, ready_timeout)
SPLIT_CONFIG_SETTER(log_level, LogLevel, log_level)
SPLIT_CONFIG_SETTER(logger, Logger, logger)
SPLIT_CONFIG_SETTER(log_handler, LogHandler, log_handler)
SPLIT_CONFIG_SETTER(user_consent, UserConsent, user_consent)

#undef SPLIT_CONFIG_SETTER

template <class Self>
Self& BasicConfig<Self>::set_fallback_treatment(std::string treatment, std::optional<std::string> config) {
    settings().fallback_treatments.global = FallbackTreatment{std::move(treatment), std::move(config)};
    return self();
}

template <class Self>
Self& BasicConfig<Self>::set_flag_fallback_treatment(std::string flag, std::string treatment,
                                                     std::optional<std::string> config) {
    settings().fallback_treatments.by_flag[std::move(flag)] =
        FallbackTreatment{std::move(treatment), std::move(config)};
    return self();
}

template <class Self>
Self& BasicConfig<Self>::set_header_hook(std::function<std::map<std::string, std::string>()> hook) {
    settings().header_hook = std::move(hook);
    return self();
}

template <class Self>
Self& BasicConfig<Self>::set_split_proxy(const std::string& base_url) {
    settings().urls = ServiceUrls::FromSplitProxy(base_url);
    return self();
}

template <class Self>
Self& BasicConfig<Self>::set_proxy(std::string url) {
    auto& proxy = settings().proxy;
    if (!proxy) proxy.emplace();
    proxy->url = std::move(url);
    return self();
}

template <class Self>
Self& BasicConfig<Self>::set_proxy_basic_auth(std::string username, std::string password) {
    auto& proxy = settings().proxy;
    if (!proxy) proxy.emplace();
    proxy->basic_auth = std::make_pair(std::move(username), std::move(password));
    return self();
}

template <class Self>
Self& BasicConfig<Self>::set_proxy_bearer_token(std::function<std::string()> token) {
    auto& proxy = settings().proxy;
    if (!proxy) proxy.emplace();
    proxy->bearer_token = std::move(token);
    return self();
}

template <class Self>
Self& BasicConfig<Self>::set_tls_pinned_public_keys(std::string host, std::vector<std::string> pins) {
    settings().tls.pinned_public_keys[std::move(host)] = std::move(pins);
    return self();
}

}  // namespace split

#endif
