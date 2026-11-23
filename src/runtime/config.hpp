#ifndef SPLIT_RUNTIME_CONFIG_HPP_
#define SPLIT_RUNTIME_CONFIG_HPP_

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/impressions.hpp"
#include "runtime/logger.hpp"

namespace split::runtime {

// Runtime configuration, ported from `config.rs`. Defaults follow the Python SDK's
// `client/config.py`.

using Millis = std::chrono::milliseconds;

// Ceiling for a user-supplied duration that is added to a clock reading (ten years). A larger value, such as
// `milliseconds::max()`, would wrap when converted to the clock's nanoseconds, so every such duration is clamped:
// ten years is "effectively never" for a timeout or a polling period.
inline constexpr Millis kMaxDuration{10LL * 365 * 24 * 3'600'000};
constexpr Millis ClampDuration(Millis d) noexcept { return d > kMaxDuration ? kMaxDuration : d; }

class Flavor;

// Whether recorded impressions and events may leave the device (client-side user consent).
// Unknown keeps recorded data in the bounded queues without sending it.
enum class Consent { kGranted, kDeclined, kUnknown };

inline constexpr const char* kSdkUrl = "https://sdk.split.io/api";
inline constexpr const char* kEventsUrl = "https://events.split.io/api";
inline constexpr const char* kAuthUrl = "https://auth.split.io/api";
inline constexpr const char* kTelemetryUrl = "https://telemetry.split.io/api";
inline constexpr const char* kStreamingUrl = "https://streaming.split.io";

struct ServiceUrls {
    std::string sdk = kSdkUrl;
    std::string events = kEventsUrl;
    std::string auth = kAuthUrl;
    std::string telemetry = kTelemetryUrl;
    std::string streaming = kStreamingUrl;

    // Points every service at one Split Proxy (Go's `SplitSyncProxyURL`).
    static ServiceUrls FromSplitProxy(std::string_view base);

    bool operator==(const ServiceUrls& o) const {
        return sdk == o.sdk && events == o.events && auth == o.auth && telemetry == o.telemetry &&
               streaming == o.streaming;
    }
};

// HTTP proxy. When unset, curl honours HTTP_PROXY, HTTPS_PROXY and NO_PROXY.
struct ProxyConfig {
    // `http://` or `https://` (proxy over TLS) URL.
    std::string url;
    std::optional<std::pair<std::string, std::string>> basic_auth;
    // Called for every request; returns the bearer token. Takes precedence over basic auth.
    std::function<std::string()> bearer_token;
};

struct TlsConfig {
    // Trusted CA certificates (PEM bundle). libcurl uses them instead of its default bundle,
    // so include the public roots when Harness is reached directly. Needs libcurl 7.77.
    std::optional<std::string> ca_pem;
    // Client certificate and private key, both in one PEM buffer.
    std::optional<std::string> client_identity_pem;
    // Public-key pins by host, each `sha256//<base64>` (libcurl syntax). A host matches exactly,
    // or `*.example.com` matches one subdomain label. A connection to a pinned host whose key
    // matches no pin fails. Needs a libcurl TLS backend that supports pinning (OpenSSL does).
    std::map<std::string, std::vector<std::string>> pinned_public_keys;
};

// Returns extra request headers. Headers the SDK owns are never overridden.
using HeaderHook = std::function<std::map<std::string, std::string>()>;

// Configuration facts known to the SDK layer, reported once in `metrics/config`.
struct TelemetryInit {
    bool sdk_url_overridden = false;
    bool events_url_overridden = false;
    bool auth_url_overridden = false;
    bool streaming_url_overridden = false;
    bool telemetry_url_overridden = false;
    bool impression_listener = false;
    std::size_t flag_sets_total = 0;
    std::size_t flag_sets_invalid = 0;
    std::size_t active_factories = 0;
    std::size_t redundant_factories = 0;
};

// Client-side persistent cache; see runtime/cache.hpp.
struct CacheConfig {
    // Directory holding the cache file. Created when missing.
    std::string directory;
    // Cached data older than this is ignored. Harness client SDKs default to 10 days; the
    // minimum is one day, as there.
    std::chrono::hours expiration{240};
    // Ignore (and replace) the cache at start, at most once per 24 hours, as `clearOnInit`.
    bool clear_on_init = false;
    // Prepended to the file name, to keep several factories apart. Only [A-Za-z0-9_-] is kept.
    std::string prefix;
};

// Replaces a period that is not positive with `fallback`, logging a warning that names it. A zero or
// negative period would otherwise spin a polling loop.
void UsePositiveRate(Millis& rate, Millis fallback, const char* name, const Logger& logger);

// Defaults of the periods the SDK repeats (the flag and segment poll default belongs to the flavor).
inline constexpr Millis kDefaultEventsPushRate{10'000};
inline constexpr Millis kDefaultMetricsRefreshRate{3'600'000};
inline constexpr Millis kDefaultImpressionsCountRefreshRate{30 * 60'000};
inline constexpr Millis kDefaultUniqueKeysRefreshRate{15 * 60'000};
inline constexpr Millis kDefaultUniqueKeysClearRate{24 * 3'600'000};

struct RuntimeConfig {
    // The product the SDK is built for decides the flavor and the identity it sends; the runtime
    // library does not choose either.
    RuntimeConfig(std::string key, std::shared_ptr<const Flavor> flavor, std::string version);

    std::string sdk_key;
    // SDK identity sent as `SplitSDKVersion`.
    std::string sdk_version;
    ServiceUrls urls;
    Millis connect_timeout{5000};
    // Longest time without receiving a byte before a request fails.
    Millis read_timeout{5000};
    // Longest a whole request may take, for a request that is not the streaming connection and has no
    // ScopedRequestDeadline. Unset: the larger of five minutes and sixty times read_timeout, so a slow but
    // steady download is never cut short while a server that drips bytes forever is. Internal (a test seam);
    // the public configuration has no such field.
    std::optional<Millis> request_timeout;
    // How long after a rejected streaming authentication (a 4xx from /v2/auth other than 408 and 429) the SDK
    // makes its one next attempt; it repeats at this interval while the key stays rejected. Unset: one hour.
    // Internal (a test seam); the public configuration has no such field.
    std::optional<Millis> auth_recovery_interval;
    Millis features_refresh_rate{60'000};
    Millis segments_refresh_rate{60'000};
    // Already validated and sorted flag sets; empty means no filter.
    std::vector<std::string> flag_sets_filter;
    std::optional<ProxyConfig> proxy;
    TlsConfig tls;
    bool labels_enabled = true;
    bool ip_addresses_enabled = true;
    std::optional<std::string> machine_name;
    std::optional<std::string> machine_ip;
    // Retry the initial synchronization in the background until it succeeds.
    bool retry_enabled = true;
    // When false, the SDK performs the initial sync only and never polls.
    bool sync_enabled = true;
    // Receive updates over the streaming connection, polling only as a fallback.
    bool streaming_enabled = true;
    HeaderHook header_hook;
    core::ImpressionsMode impressions_mode = core::ImpressionsMode::kOptimized;
    // Use `SanitizeImpressionsRefreshRate` for Python's per-mode minimums.
    Millis impressions_refresh_rate{300'000};
    std::size_t impressions_bulk_size = 2000;
    std::size_t impressions_queue_size = 10000;
    Millis events_push_rate = kDefaultEventsPushRate;
    // Non-zero and shorter than the push rate: when the first events push happens.
    Millis events_first_push_window{0};
    std::size_t events_bulk_size = 2000;
    std::size_t events_queue_size = 10000;
    // Usage statistics (`metricsRefreshRate`).
    Millis metrics_refresh_rate = kDefaultMetricsRefreshRate;
    Millis impressions_count_refresh_rate = kDefaultImpressionsCountRefreshRate;
    Millis unique_keys_refresh_rate = kDefaultUniqueKeysRefreshRate;
    Millis unique_keys_clear_rate = kDefaultUniqueKeysClearRate;
    // How long stopping the runtime may spend flushing queued data.
    Millis flush_timeout{5000};
    TelemetryInit telemetry_init;
    Logger logger;
    // Where the server-side and client-side SDKs differ (see `runtime/flavor.hpp`). Server-side
    // unless the configuration sets a device key.
    std::shared_ptr<const Flavor> flavor;
    // Largest accepted HTTP response body, in bytes; unlimited when unset. Set for client-side SDKs.
    std::optional<std::size_t> max_response_bytes;
    // Initial consent for impressions and events. Changed later through the factory.
    Consent consent = Consent::kGranted;
    // Client-side mode: persist the synchronized definitions here between runs.
    std::optional<CacheConfig> cache;

    // `_sanitize_impressions_mode`: Debug defaults to 60 s with a 1 s minimum, the other modes
    // default to 300 s with a 60 s minimum. A requested period that is not positive picks the default.
    // This overload is the server-side behaviour; the flavor overload applies the minimum only when
    // the flavor does (the client-side SDK keeps any positive period, like Dart).
    static Millis SanitizeImpressionsRefreshRate(core::ImpressionsMode mode, std::optional<Millis> requested);
    static Millis SanitizeImpressionsRefreshRate(core::ImpressionsMode mode, std::optional<Millis> requested,
                                                 const Flavor& flavor);

    // Replaces every polling and recording period that is not positive with its default, logging a
    // warning for each (Dart: a rate <= 0 falls back to the default). The flag and segment polls pick
    // the flavor's default. Positive values are kept as they are. The runtime does this on creation, so
    // a zero never turns into a busy loop.
    void NormalizeRates();
    // This configuration with `NormalizeRates` applied, for member initializers.
    RuntimeConfig Normalized() && {
        NormalizeRates();
        return std::move(*this);
    }
};

// Masks an SDK key for logs, keeping only its last 4 characters.
std::string MaskKey(std::string_view key);

// Wall-clock milliseconds since the Unix epoch.
std::int64_t NowMs();

}  // namespace split::runtime

#endif
