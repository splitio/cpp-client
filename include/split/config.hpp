#ifndef SPLIT_CONFIG_HPP_
#define SPLIT_CONFIG_HPP_

#include <chrono>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "split/storage.hpp"
#include "split/types.hpp"

namespace split {

// Factory configuration. Build one with `Config{}` and change the fields you need.
//
// Defaults. The field names and the server-side defaults come from the Python SDK's `client/config.py`; the
// client-side defaults (60 s polling, `ready_timeout`, a client_side::SplitFactory's key handling) follow the
// Dart SDK. Where this SDK deliberately differs from Dart or Java, the field's comment says so:
//   - polling is 60 s for flags and for segments or memberships on both flavors, as in the SDK spec, Dart and
//     Java (the Python SDK uses 30 s);
//   - the bulk sizes are 2000 impressions and 2000 events per request, as in the SDK spec; Dart has no such
//     setting;
//   - events_push_rate (10 s) and events_queue_size (10,000) are tuned for short device sessions; Dart pushes
//     every 60 s;
//   - connection_timeout is 5 s, shorter than Java's 15 s; read_timeout, when unset, is the same value;
//   - durations are std::chrono::milliseconds, where Dart takes whole seconds. Any std::chrono duration that
//     converts without loss can be assigned (`60s`, `500ms`), and the type makes a unit mistake a compile
//     error, so the field types are the same for every period.
// docs/client-side-parity.md lists every difference.
//
// One struct for both flavors, as the Dart SDK has one SplitClientConfig for both (the flavor is the factory
// you construct, not a field). An option that belongs to the other flavor is not a compile error: a
// server_side::SplitFactory ignores the device options (device_cache, and the key and IP settings noted
// below), and a client_side::SplitFactory refuses the server-only ones (redis, storage_wrapper, the localhost
// key), logging the reason and returning a factory that does nothing, as for any invalid configuration.
//
// Compatibility. Config and the option structs below are plain structs that callers fill field by field, and
// the library is static unless BUILD_SHARED_LIBS is set. A field may be added in a minor release (it comes with a
// default, so existing code keeps its behavior) but never removed or reordered within a major version. Adding a
// field changes the size and layout of the struct, so a shared build of the library is only compatible with code
// compiled against the same version of these headers; nothing is exported with a stable ABI, and the headers
// carry no export annotations. Rebuild what links a shared build when the library's version changes.

// How much of the impression stream is sent to Harness. kOptimized skips repeats of the same
// key, flag and treatment within the current hour and sends their counts. kDebug sends every
// impression. kNone sends no impressions, only counts and unique keys.
enum class ImpressionsMode { kOptimized, kDebug, kNone };

// A treatment, and optionally its configuration, to serve in place of control.
struct FallbackTreatment {
    std::string treatment;
    std::optional<std::string> config;
};

// Treatments returned instead of control, globally or per flag (`fallbackTreatments`).
struct FallbackTreatments {
    std::optional<FallbackTreatment> global;
    std::map<std::string, FallbackTreatment> by_flag;
};

// Split service URLs. `FromSplitProxy` points every service at one Split Proxy.
struct ServiceUrls {
    std::string sdk = "https://sdk.split.io/api";
    std::string events = "https://events.split.io/api";
    std::string auth = "https://auth.split.io/api";
    std::string telemetry = "https://telemetry.split.io/api";
    std::string streaming = "https://streaming.split.io";

    static ServiceUrls FromSplitProxy(const std::string& base);
};

// HTTP proxy (`proxyUrl`). Without one, libcurl honours HTTP_PROXY, HTTPS_PROXY and NO_PROXY.
// The URL must start with http:// or https://; otherwise the factory constructor throws
// SdkError (kStart) instead of ignoring the proxy.
struct ProxyConfig {
    std::string url;
    std::optional<std::pair<std::string, std::string>> basic_auth;
    // Called for every request; returns a bearer token. Takes precedence over basic auth.
    std::function<std::string()> bearer_token;
};

// Custom TLS trust, client certificate and public-key pinning for every HTTPS request.
struct TlsConfig {
    // Trusted CA certificates (PEM). Replaces libcurl's default bundle. Needs libcurl 7.77.
    std::optional<std::string> ca_pem;
    // Client certificate and private key in one PEM buffer. Needs libcurl 7.77.
    std::optional<std::string> client_identity_pem;
    // Public-key pins by host, each in libcurl syntax `sha256//<base64 SHA-256 of the SPKI>`.
    // A host matches exactly, or `*.example.com` matches one subdomain label. A connection to a
    // pinned host that presents a key matching no pin fails. Keep a spare pin for rotation. Not
    // every libcurl TLS backend supports pinning; an unsupported one fails the request with a
    // configuration error instead of silently skipping the pin.
    std::map<std::string, std::vector<std::string>> pinned_public_keys;
};

// Which flags the SDK synchronizes (`flagSetsFilter`). It is a class, not a plain list of sets, so that other
// ways to select flags (by name, as the JavaScript SDKs allow) can be added later without changing `Config` or
// the code that sets it. Only selection by set exists today, and it is the only filter sent to the service.
//
//     config.flag_filter = split::FlagFilter::BySets({"checkout", "search"});
class FlagFilter {
public:
    // Flags that belong to at least one of `sets`. The names are checked when the factory is created:
    // trimmed, lower-cased, deduplicated and sorted, and invalid ones are logged and dropped.
    static FlagFilter BySets(std::vector<std::string> sets) {
        FlagFilter filter;
        filter.sets_ = std::move(sets);
        return filter;
    }

    // The sets as given, before they are checked.
    const std::vector<std::string>& sets() const noexcept { return sets_; }

private:
    std::vector<std::string> sets_;
};

struct Config {
    using Millis = std::chrono::milliseconds;

    // HTTP connect timeout (`connectionTimeout`), and the read timeout too unless read_timeout is set. The
    // default is 5 s, as in the Rust SDK for cold connections. Any value you set is used as it is.
    Millis connection_timeout{5000};
    // Longest time a request may go without receiving a byte (`readTimeout`). Unset uses connection_timeout.
    std::optional<Millis> read_timeout;
    // Receive updates over streaming, polling while streaming is down (`streamingEnabled`).
    bool streaming_enabled = true;
    // Flag polling period (`featuresRefreshRate`). In localhost mode it is the refresh period. Unset picks
    // 60 s for a server_side::SplitFactory and for a client_side::SplitFactory (localhost: 30 s).
    std::optional<Millis> features_refresh_rate;
    // Segment polling period (`segmentsRefreshRate`); for a client_side::SplitFactory, the membership
    // polling period. Unset picks the same defaults as `features_refresh_rate`.
    std::optional<Millis> segments_refresh_rate;
    // Usage statistics period (`metricsRefreshRate`, minimum 60 s).
    Millis metrics_refresh_rate{3'600'000};
    // Impressions delivery period. Unset picks 60 s in Debug mode and 300 s otherwise; the
    // minimums are 1 s and 60 s.
    std::optional<Millis> impressions_refresh_rate;
    std::size_t impressions_bulk_size = 2000;
    // Impressions kept for delivery, and for the impression listener, before new ones are
    // dropped. 0 is invalid: it is logged and replaced by the default. The default is 10,000, a bound for the
    // memory of a device or set-top box; the JavaScript and mobile SDKs default to 30,000.
    std::size_t impressions_queue_size = 10000;
    // Events delivery period (`eventsPushRate`). The default is 10 s, so data from a short-lived device session
    // goes out soon; the JavaScript and Dart SDKs push every 60 s and the mobile SDKs every 1800 s.
    Millis events_push_rate{10'000};
    // When non-zero and shorter than events_push_rate, the first events push happens after this
    // long, so events from a short-lived session are not left waiting for a full period
    // (`eventsFirstPushWindow`; Harness client SDKs use 10 s). The default 0 turns it off: with a 10 s
    // period a separate first window would change nothing.
    Millis events_first_push_window{0};
    std::size_t events_bulk_size = 2000;
    // Events kept for delivery before new ones are dropped. 0 is invalid: it is logged and
    // replaced by the default. The default is 10,000, as in the mobile SDKs (JavaScript: 500).
    std::size_t events_queue_size = 10000;
    bool labels_enabled = true;
    // Server-side only (`IPAddressesEnabled`). When false, machine name and IP are neither sent (the
    // SplitSDKMachineIP and SplitSDKMachineName headers, the consumer-mode metadata) nor put in impressions;
    // both read "NA". A client_side::SplitFactory ignores this setting, and machine_name and machine_ip
    // below, whatever their values: it never detects or sends a host name or IP address, since an address
    // identifies a person on a device. So `true` here does not make a device send one.
    bool ip_addresses_enabled = true;
    ImpressionsMode impressions_mode = ImpressionsMode::kOptimized;
    ImpressionListener impression_listener;
    std::optional<std::string> machine_name;
    std::optional<std::string> machine_ip;
    // Only synchronize the flags this selects (`flagSetsFilter`). Unset synchronizes every flag. Not used with
    // the Redis and StorageWrapper consumer modes, where it is discarded with a warning.
    std::optional<FlagFilter> flag_filter;
    FallbackTreatments fallback_treatments;
    ServiceUrls urls;
    std::optional<ProxyConfig> proxy;
    TlsConfig tls;
    // Extra request headers. Headers the SDK sets itself are never overridden.
    std::function<std::map<std::string, std::string>()> header_hook;
    // When false, the SDK synchronizes once and never polls.
    bool sync_enabled = true;
    // Retry the initial synchronization in the background until it succeeds.
    bool retry_enabled = true;
    // How long `destroy` may spend flushing impressions, events and telemetry.
    Millis flush_timeout{5000};
    // How long after the factory is created the SDK may take to become ready before kSdkReadyTimedOut fires
    // (`readyTimeout`; the Dart and JavaScript SDKs default to 10 s too). A timer on its own thread fires the
    // event; nobody has to call WaitUntilReady or BlockUntilReady. A client_side::SplitFactory times each key
    // separately: the first key's window starts at creation, and a key added later with factory.client(key)
    // gets the time left until the factory's deadline, or a full window of its own when that has passed. The
    // event fires only for a key that is not ready then, and never after kSdkReady. It does not stop the
    // initialization: kSdkReady can still follow, and evaluations before it return control. Zero or a negative
    // value turns the timer off. WaitUntilReady and BlockUntilReady keep their own timeouts. Destroy cancels
    // the timer.
    Millis ready_timeout{10'000};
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
    // Receives the SDK's log lines. Unset writes warnings and errors to stderr.
    Logger logger;
    // The options below apply to a client_side::SplitFactory only; a server_side::SplitFactory ignores them.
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
    // Initial consent for sending impressions and events. Standalone and device modes only; it
    // is ignored with localhost and consumer modes, which send nothing through the SDK. Change it
    // later with Factory::SetUserConsent.
    UserConsent user_consent = UserConsent::kGranted;
    // client_side::SplitFactory only: largest accepted HTTP response body, in bytes. 0 is invalid.
    std::size_t device_max_response_bytes = 8 * 1024 * 1024;
};

}  // namespace split

#endif
