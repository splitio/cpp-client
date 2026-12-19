#ifndef SPLIT_CONFIG_HPP_
#define SPLIT_CONFIG_HPP_

#include <chrono>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "split/types.hpp"

namespace split {

// The factory configuration. Each product has its own: `server_side::Config` and `client_side::Config`. Both start
// with every option at the library's default; call the setters for the options you want to change. Every setter
// returns the Config, so calls can be chained:
//
//     split::client_side::Config config;
//     config.set_ready_timeout(std::chrono::seconds(15)).set_streaming_enabled(false).set_logger(MyLogger);
//
// A factory takes only its own product's Config, so an option that belongs to the other product does not compile.
//
// Defaults live in the library. A Config holds only a pointer to settings that the library owns, so an option you
// do not set gets the default of the library the application runs with, and a patch release that changes a default
// reaches a shared build without a rebuild. The setter comments give today's defaults.
//
// Compatibility. A Config's size and layout never change: a new option is a new setter, which keeps both API and ABI
// compatibility. Patch releases preserve API and ABI compatibility. A 0.x minor release may change the API or ABI;
// from 1.0.0, minor and patch releases preserve compatibility within the major version.
//
// Defaults and parity. The option names and the server-side defaults come from the Python SDK's `client/config.py`;
// the client-side defaults (60 s polling, the ready timeout, a client_side::SplitFactory's key handling) follow the
// Dart SDK. Durations are std::chrono::milliseconds, where Dart takes whole seconds: any std::chrono duration that
// converts without loss can be passed (`60s`, `500ms`), and a unit mistake is a compile error.
// docs/client-side-parity.md lists every difference from the other SDKs.

// The settings a Config points to. Defined inside the library.
struct CommonSettings;
namespace detail {
struct ConfigAccess;
}  // namespace detail

// How much of the impression stream is sent to Harness. kOptimized skips repeats of the same
// key, flag and treatment within the current hour and sends their counts. kDebug sends every
// impression. kNone sends no impressions, only counts and unique keys.
enum class ImpressionsMode { kOptimized, kDebug, kNone };

// Which flags the SDK synchronizes (`flagSetsFilter`). It is a class, not a plain list of sets, so that other
// ways to select flags (by name, as the JavaScript SDKs allow) can be added later without changing `Config` or
// the code that sets it. Only selection by set exists today, and it is the only filter sent to the service.
//
//     config.set_flag_filter(split::FlagFilter::BySets({"checkout", "search"}));
class FlagFilter {
public:
    // No filter: every flag.
    FlagFilter();

    // Flags that belong to at least one of `sets`. The names are checked when the factory is created:
    // trimmed, lower-cased, deduplicated and sorted, and invalid ones are logged and dropped.
    static FlagFilter BySets(std::vector<std::string> sets);

    // The sets as given, before they are checked.
    const std::vector<std::string>& sets() const noexcept;

private:
    struct State;
    std::shared_ptr<const State> state_;
};

// What both products' Configs hold: a pointer to the settings. It has no setters of its own; see BasicConfig.
class CommonConfig {
public:
    CommonConfig(const CommonConfig& other);
    CommonConfig& operator=(const CommonConfig& other);
    ~CommonConfig();

protected:
    explicit CommonConfig(std::unique_ptr<CommonSettings> settings);
    CommonSettings& settings() noexcept { return *settings_; }

private:
    friend struct detail::ConfigAccess;
    std::unique_ptr<CommonSettings> settings_;
};

// The options both products have. `Self` is the product's Config, which every setter returns.
template <class Self>
class BasicConfig : public CommonConfig {
public:
    // HTTP connect timeout (`connectionTimeout`), and the read timeout too unless set_read_timeout is called. The
    // default is 5 s, as in the Rust SDK for cold connections (Java: 15 s).
    Self& set_connection_timeout(std::chrono::milliseconds timeout);
    // Longest time a request may go without receiving a byte (`readTimeout`). By default, the connection timeout.
    Self& set_read_timeout(std::chrono::milliseconds timeout);
    // Receive updates over streaming, polling while streaming is down (`streamingEnabled`). On by default.
    Self& set_streaming_enabled(bool enabled);
    // Flag polling period (`featuresRefreshRate`). In localhost mode it is the refresh period. The default is
    // 60 s for both products (localhost: 30 s).
    Self& set_features_refresh_rate(std::chrono::milliseconds rate);
    // Segment polling period (`segmentsRefreshRate`); for a client_side::SplitFactory, the membership polling
    // period. The defaults are those of set_features_refresh_rate.
    Self& set_segments_refresh_rate(std::chrono::milliseconds rate);
    // Usage statistics period (`metricsRefreshRate`, minimum 60 s; a shorter one is logged and replaced by the
    // default). The default is 3600 s.
    Self& set_metrics_refresh_rate(std::chrono::milliseconds rate);
    // Impressions delivery period. The default is 60 s in Debug mode and 300 s otherwise; the minimums are 1 s
    // and 60 s.
    Self& set_impressions_refresh_rate(std::chrono::milliseconds rate);
    // Impressions per request. The default is 2000.
    Self& set_impressions_bulk_size(std::size_t size);
    // Impressions kept for delivery, and for the impression listener, before new ones are dropped. 0 is invalid:
    // it is logged and replaced by the default. The default is 10,000, a bound for the memory of a device or
    // set-top box; the JavaScript and mobile SDKs default to 30,000.
    Self& set_impressions_queue_size(std::size_t size);
    // Events delivery period (`eventsPushRate`). The default is 10 s, so data from a short-lived device session
    // goes out soon; the JavaScript and Dart SDKs push every 60 s and the mobile SDKs every 1800 s.
    Self& set_events_push_rate(std::chrono::milliseconds rate);
    // When non-zero and shorter than the events push rate, the first events push happens after this long, so
    // events from a short-lived session are not left waiting for a full period (`eventsFirstPushWindow`; Harness
    // client SDKs use 10 s). The default is 0, which turns it off: with a 10 s period a separate first window
    // would change nothing.
    Self& set_events_first_push_window(std::chrono::milliseconds window);
    // Events per request. The default is 2000.
    Self& set_events_bulk_size(std::size_t size);
    // Events kept for delivery before new ones are dropped. 0 is invalid: it is logged and replaced by the
    // default. The default is 10,000, as in the mobile SDKs (JavaScript: 500).
    Self& set_events_queue_size(std::size_t size);
    // Send the rule that decided each treatment with its impression (`labelsEnabled`). On by default.
    Self& set_labels_enabled(bool enabled);
    // How much of the impression stream is sent (`impressionsMode`). The default is kOptimized.
    Self& set_impressions_mode(ImpressionsMode mode);
    // Receives every impression, possibly on SDK threads.
    Self& set_impression_listener(ImpressionListener listener);
    // Only synchronize the flags this selects (`flagSetsFilter`). By default every flag is synchronized. Not used
    // with the Redis and StorageWrapper consumer modes, where it is discarded with a warning.
    Self& set_flag_filter(FlagFilter filter);
    // The treatment, and optionally its configuration, returned instead of control for any flag
    // (`fallbackTreatments.global`).
    Self& set_fallback_treatment(std::string treatment, std::optional<std::string> config = std::nullopt);
    // The treatment returned instead of control for `flag` (`fallbackTreatments.byFlag`). It takes precedence over
    // set_fallback_treatment.
    Self& set_flag_fallback_treatment(std::string flag, std::string treatment,
                                      std::optional<std::string> config = std::nullopt);
    // Split service URLs. The defaults are https://sdk.split.io/api, https://events.split.io/api,
    // https://auth.split.io/api, https://telemetry.split.io/api and https://streaming.split.io.
    Self& set_sdk_url(std::string url);
    Self& set_events_url(std::string url);
    Self& set_auth_url(std::string url);
    Self& set_telemetry_url(std::string url);
    Self& set_streaming_url(std::string url);
    // Points every service URL at one Split Proxy at `base_url`.
    Self& set_split_proxy(const std::string& base_url);
    // HTTP proxy (`proxyUrl`). Without one, libcurl honours HTTP_PROXY, HTTPS_PROXY and NO_PROXY. The URL must start
    // with http:// or https://; otherwise the factory constructor throws SdkError (kStart) instead of ignoring the
    // proxy. Setting proxy credentials without a proxy URL fails the same way.
    Self& set_proxy(std::string url);
    // Basic credentials for the HTTP proxy.
    Self& set_proxy_basic_auth(std::string username, std::string password);
    // Called for every request; returns a bearer token for the HTTP proxy. Takes precedence over basic auth.
    Self& set_proxy_bearer_token(std::function<std::string()> token);
    // Trusted CA certificates (PEM) for every HTTPS request. Replaces libcurl's default trust: nothing else is
    // trusted. Needs libcurl 7.77 and a TLS backend that supports it (OpenSSL, GnuTLS, mbedTLS, wolfSSL, Schannel);
    // Apple's Secure Transport is refused with a configuration error.
    Self& set_tls_ca_pem(std::string pem);
    // Client certificate and private key in one PEM buffer. Needs libcurl 7.77.
    Self& set_tls_client_identity_pem(std::string pem);
    // Public-key pins for `host`, each in libcurl syntax `sha256//<base64 SHA-256 of the SPKI>`; replaces any pins
    // set before for that host. A host matches exactly, or `*.example.com` matches one subdomain label; case and one
    // trailing dot (`sdk.split.io.`) are ignored. A connection to a pinned host that presents a key matching no pin
    // fails. Keep a spare pin for rotation. An empty list, an empty pin or a pin that contains ';' is rejected when
    // the factory is created (SdkError, kStart), never skipped. Not every libcurl TLS backend supports pinning; an
    // unsupported one fails the request with a configuration error instead of silently skipping the pin. While any
    // pin is configured, HTTP redirects are not followed (a 3xx response fails the request), so a redirect cannot
    // reach a pinned host without its pins being checked.
    Self& set_tls_pinned_public_keys(std::string host, std::vector<std::string> pins);
    // Extra request headers. Headers the SDK sets itself are never overridden.
    Self& set_header_hook(std::function<std::map<std::string, std::string>()> hook);
    // When false, the SDK synchronizes once and never polls. On by default.
    Self& set_sync_enabled(bool enabled);
    // Retry the initial synchronization in the background until it succeeds. On by default.
    Self& set_retry_enabled(bool enabled);
    // How long each flush phase of `Destroy()` may take. There are two phases: the delivery thread ends (a request
    // it has in flight is cut after this long), then the final flush of impressions, events and telemetry gets a
    // full timeout of its own. `Destroy()` may therefore take up to about twice this, plus the time to join the
    // SDK's threads. The default is 5 s.
    Self& set_flush_timeout(std::chrono::milliseconds timeout);
    // How long after the factory is created the SDK may take to become ready before kSdkReadyTimedOut fires
    // (`readyTimeout`; the default is 10 s, as in the Dart and JavaScript SDKs). A timer on its own thread fires
    // the event; nobody has to wait. A client_side::SplitFactory times each key separately: the first key's window
    // starts at creation, and a key added later with factory.client(key) gets the time left until the factory's
    // deadline, or a full window of its own when that has passed. The event fires only for a key that is not
    // ready then, and never after kSdkReady. It does not stop the initialization: kSdkReady can still follow, and
    // evaluations before it return control. Zero or a negative value turns the timer off. (A server-side
    // factory's BlockUntilReady keeps its own timeout.) Destroy cancels the timer.
    Self& set_ready_timeout(std::chrono::milliseconds timeout);
    // Logging. By default the SDK writes warnings and errors to stderr, one line each:
    //
    //     2026-12-19T10:15:02.123Z WARN  [split#1] [tid 4242] sync:streaming: Falling back to polling. Reason: ...
    //
    // (UTC timestamp, level, factory id, thread id, component, message). The README's Logging section describes what
    // each level adds and what is never logged.
    //
    // The least severe level written (kWarning by default). kInfo adds the startup line (SDK version, platform and
    // effective configuration) and lifecycle events: ready, sync mode changes, shutdown. kDebug adds per-request and
    // per-update detail. kNone writes nothing. The SPLIT_LOG_LEVEL environment variable (debug, info, warn, error or
    // none, read when the factory is created) overrides this, so logging can be raised on a device without a rebuild.
    // The level applies to set_logger and set_log_handler as well as to stderr.
    Self& set_log_level(LogLevel level);
    // Receives the SDK's log lines as text instead of stderr, possibly on SDK threads. An exception it throws is
    // ignored. Lines below the log level are not passed.
    Self& set_logger(Logger logger);
    // Receives each log line with its level, time, component, code, factory id and thread id, for structured logging
    // (JSON, journald, an application's own telemetry). Takes precedence over set_logger. Same rules as set_logger.
    Self& set_log_handler(LogHandler handler);
    // Initial consent for sending impressions and events; kGranted by default. Standalone and device modes only:
    // it is ignored with localhost and consumer modes, which send nothing through the SDK. Change it later with
    // Factory::SetUserConsent.
    Self& set_user_consent(UserConsent consent);

protected:
    explicit BasicConfig(std::unique_ptr<CommonSettings> settings);

private:
    Self& self() noexcept { return static_cast<Self&>(*this); }
};

}  // namespace split

#endif
