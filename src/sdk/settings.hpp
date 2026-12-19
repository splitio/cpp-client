#ifndef SPLIT_SDK_SETTINGS_HPP_
#define SPLIT_SDK_SETTINGS_HPP_

#include <chrono>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "split/config.hpp"
#include "split/types.hpp"

namespace split {

// The settings behind the public Config classes (split/config.hpp). They live inside the library, so their layout and
// their defaults are the library's own: an application only ever holds a pointer to them, and gets the defaults of
// the library it runs with. The public setters write these fields; the SDK reads them when a factory is created.
// The comments on the setters in split/config.hpp describe each option.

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
    // Trusted CA certificates (PEM). Replaces libcurl's default trust: nothing else is trusted. Needs
    // libcurl 7.77 and a TLS backend that supports it (OpenSSL, GnuTLS, mbedTLS, wolfSSL, Schannel);
    // Apple's Secure Transport is refused with a configuration error.
    std::optional<std::string> ca_pem;
    // Client certificate and private key in one PEM buffer. Needs libcurl 7.77.
    std::optional<std::string> client_identity_pem;
    // Public-key pins by host, each in libcurl syntax `sha256//<base64 SHA-256 of the SPKI>`.
    // A host matches exactly, or `*.example.com` matches one subdomain label; case and one trailing dot
    // (`sdk.split.io.`) are ignored. A connection to a pinned host that presents a key matching no pin
    // fails. Keep a spare pin for rotation. An entry with an empty list, an empty pin or a pin that
    // contains ';' is rejected when the factory is created (SdkError, kStart), never skipped. Not
    // every libcurl TLS backend supports pinning; an unsupported one fails the request with a
    // configuration error instead of silently skipping the pin. While any pin is configured, HTTP
    // redirects are not followed (a 3xx response fails the request), so a redirect cannot reach a
    // pinned host without its pins being checked.
    std::map<std::string, std::vector<std::string>> pinned_public_keys;
};

struct CommonSettings {
    using Millis = std::chrono::milliseconds;

    CommonSettings() = default;
    CommonSettings(const CommonSettings&) = default;
    CommonSettings& operator=(const CommonSettings&) = default;
    CommonSettings(CommonSettings&&) = default;
    CommonSettings& operator=(CommonSettings&&) = default;
    virtual ~CommonSettings() = default;
    // A copy of the whole settings object, product options included.
    virtual std::unique_ptr<CommonSettings> Clone() const { return std::make_unique<CommonSettings>(*this); }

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
    ImpressionsMode impressions_mode = ImpressionsMode::kOptimized;
    ImpressionListener impression_listener;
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
    // How long each flush phase of `Destroy()` may take. There are two phases: the delivery thread ends (a request it
    // has in flight is cut after this long), then the final flush of impressions, events and telemetry gets a full
    // timeout of its own. `Destroy()` may therefore take up to about twice `flush_timeout`, plus the time to join
    // the SDK's threads.
    Millis flush_timeout{5000};
    // How long after the factory is created the SDK may take to become ready before kSdkReadyTimedOut fires
    // (`readyTimeout`; the Dart and JavaScript SDKs default to 10 s too). A timer on its own thread fires the
    // event; nobody has to wait. A client_side::SplitFactory times each key
    // separately: the first key's window starts at creation, and a key added later with factory.client(key)
    // gets the time left until the factory's deadline, or a full window of its own when that has passed. The
    // event fires only for a key that is not ready then, and never after kSdkReady. It does not stop the
    // initialization: kSdkReady can still follow, and evaluations before it return control. Zero or a negative
    // value turns the timer off. (A server-side factory's BlockUntilReady keeps its own timeout.) Destroy cancels
    // the timer.
    Millis ready_timeout{10'000};
    // The least severe level written. SPLIT_LOG_LEVEL overrides it when the factory is created.
    LogLevel log_level = LogLevel::kWarning;
    // Receives the SDK's log lines, possibly on SDK threads. Unset (and without log_handler) writes to stderr. An
    // exception it throws is ignored.
    Logger logger;
    // Receives each log line as a LogRecord. Takes precedence over `logger`.
    LogHandler log_handler;
    // Initial consent for sending impressions and events. Standalone and device modes only; it
    // is ignored with localhost and consumer modes, which send nothing through the SDK. Change it
    // later with Factory::SetUserConsent.
    UserConsent user_consent = UserConsent::kGranted;
};

}  // namespace split

#endif
