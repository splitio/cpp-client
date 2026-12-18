#include <cstdlib>
#include <iostream>
#include <map>
#include <mutex>

#ifndef _WIN32
#include <pthread.h>
#endif

#include "runtime/flavor.hpp"
#include "sdk/inner.hpp"
#include "split/version.hpp"

namespace split {

ServiceUrls ServiceUrls::FromSplitProxy(const std::string& base) {
    const auto r = runtime::ServiceUrls::FromSplitProxy(base);
    ServiceUrls urls;
    urls.sdk = r.sdk;
    urls.events = r.events;
    urls.auth = r.auth;
    urls.telemetry = r.telemetry;
    urls.streaming = r.streaming;
    return urls;
}

struct FlagFilter::State {
    std::vector<std::string> sets;
};

FlagFilter::FlagFilter() = default;

FlagFilter FlagFilter::BySets(std::vector<std::string> sets) {
    FlagFilter filter;
    filter.state_ = std::make_shared<const State>(State{std::move(sets)});
    return filter;
}

const std::vector<std::string>& FlagFilter::sets() const noexcept {
    static const std::vector<std::string> kNone;
    return state_ ? state_->sets : kNone;
}

CommonConfig::CommonConfig(std::unique_ptr<CommonSettings> settings) : settings_(std::move(settings)) {}

CommonConfig::CommonConfig(const CommonConfig& other) : settings_(other.settings_->Clone()) {}

CommonConfig& CommonConfig::operator=(const CommonConfig& other) {
    if (this != &other) settings_ = other.settings_->Clone();
    return *this;
}

CommonConfig::~CommonConfig() = default;

namespace detail {

namespace {

std::mutex& RegistryMutex() {
    static std::mutex m;
    return m;
}

std::map<std::string, std::size_t>& Registry() {
    static std::map<std::string, std::size_t> factories;
    return factories;
}

// A child created by fork() has only the forking thread. Without these handlers a thread that was
// inside the registry at that moment leaves its lock held for ever, and the first factory the child
// creates would wait on it. The lock is taken across the fork so no one holds it, then released on
// both sides. The child also forgets the factories it inherited: their threads are gone, so they
// are not live, and counting them would warn about "redundant" factories and skew telemetry.
void InstallForkHandlers() {
#ifndef _WIN32
    static const bool installed = [] {
        pthread_atfork([] { RegistryMutex().lock(); }, [] { RegistryMutex().unlock(); },
                       [] {
                           Registry().clear();
                           RegistryMutex().unlock();
                       });
        return true;
    }();
    (void)installed;
#endif
}

core::ImpressionsMode ToCore(ImpressionsMode mode) {
    switch (mode) {
        case ImpressionsMode::kDebug: return core::ImpressionsMode::kDebug;
        case ImpressionsMode::kNone: return core::ImpressionsMode::kNone;
        case ImpressionsMode::kOptimized: break;
    }
    return core::ImpressionsMode::kOptimized;
}

}  // namespace

std::pair<std::size_t, std::size_t> RegisterFactory(const std::string& sdk_key, const runtime::Logger& logger) {
    InstallForkHandlers();
    std::lock_guard<std::mutex> lock(RegistryMutex());
    auto& factories = Registry();
    const auto it = factories.find(sdk_key);
    if (it != factories.end() && it->second > 0) {
        const auto n = it->second;
        logger.Warning("factory instantiation: You already have " + std::to_string(n) +
                       (n == 1 ? " factory" : " factories") +
                       " with this SDK Key. We recommend keeping only one instance of the factory at all times "
                       "(Singleton pattern) and reusing it throughout your application.");
    } else if (it == factories.end() && !factories.empty()) {
        logger.Warning(
            "factory instantiation: You already have an instance of the Split factory. Make sure you definitely want "
            "this additional instance. We recommend keeping only one instance of the factory at all times (Singleton "
            "pattern) and reusing it throughout your application.");
    }
    ++factories[sdk_key];
    std::size_t active = 0;
    std::size_t redundant = 0;
    for (const auto& [_, n] : factories) {
        active += n;
        redundant += n > 0 ? n - 1 : 0;
    }
    return {active, redundant};
}

void UnregisterFactory(const std::string& sdk_key) {
    std::lock_guard<std::mutex> lock(RegistryMutex());
    auto& factories = Registry();
    const auto it = factories.find(sdk_key);
    if (it == factories.end()) return;
    if (it->second > 0) --it->second;
    if (it->second == 0) factories.erase(it);
}

std::size_t ActiveFactories(const std::string& sdk_key) {
    std::lock_guard<std::mutex> lock(RegistryMutex());
    const auto it = Registry().find(sdk_key);
    return it == Registry().end() ? 0 : it->second;
}

runtime::Logger MakeLogger(const split::Logger& logger) {
    if (logger) {
        return runtime::Logger([logger](runtime::LogLevel level, const std::string& message) {
            LogLevel out = LogLevel::kError;
            switch (level) {
                case runtime::LogLevel::kDebug: out = LogLevel::kDebug; break;
                case runtime::LogLevel::kInfo: out = LogLevel::kInfo; break;
                case runtime::LogLevel::kWarning: out = LogLevel::kWarning; break;
                case runtime::LogLevel::kError: out = LogLevel::kError; break;
            }
            try {
                logger(out, message);
            } catch (...) {
            }
        });
    }
    return runtime::Logger([](runtime::LogLevel level, const std::string& message) {
        if (level == runtime::LogLevel::kWarning) std::cerr << "[split] WARNING " << message << '\n';
        if (level == runtime::LogLevel::kError) std::cerr << "[split] ERROR " << message << '\n';
    });
}

void Emit(const runtime::Logger& logger, const core::Logs& logs) {
    for (const auto& entry : logs) {
        if (entry.level == core::LogLevel::kError) {
            logger.Error(entry.message);
        } else {
            logger.Warning(entry.message);
        }
    }
}

core::Json ToJson(const Value& value) {
    return std::visit(
        [](const auto& v) -> core::Json {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, std::nullptr_t>) {
                return core::Json(nullptr);
            } else if constexpr (std::is_same_v<T, std::vector<std::string>>) {
                core::Json out = core::Json::array();
                for (const auto& s : v) out.push_back(s);
                return out;
            } else {
                return core::Json(v);
            }
        },
        value);
}

core::Json ToJson(const std::map<std::string, Value>& map) {
    core::Json out = core::Json::object();
    for (const auto& [k, v] : map) out[k] = ToJson(v);
    return out;
}

std::string HomeDirectory() {
    if (const char* home = std::getenv("HOME"); home && *home) return home;
    if (const char* profile = std::getenv("USERPROFILE"); profile && *profile) return profile;
    return ".";
}

namespace {

void CopyRecording(const CommonSettings& config, runtime::RuntimeConfig& rc, core::Logs& logs) {
    rc.metrics_refresh_rate = config.metrics_refresh_rate;
    if (config.metrics_refresh_rate < std::chrono::seconds(60)) {
        core::AddWarning(logs, "metricRefreshRate parameter minimum value is 60 seconds, defaulting to 3600 seconds.");
        rc.metrics_refresh_rate = std::chrono::seconds(3600);
    }
    rc.impressions_mode = ToCore(config.impressions_mode);
    rc.impressions_bulk_size = config.impressions_bulk_size;
    rc.impressions_queue_size = config.impressions_queue_size;
    if (config.impressions_queue_size == 0) {
        core::AddWarning(logs, "impressionsQueueSize must be greater than 0, defaulting to " +
                                   std::to_string(CommonSettings{}.impressions_queue_size) + ".");
        rc.impressions_queue_size = CommonSettings{}.impressions_queue_size;
    }
    rc.events_push_rate = config.events_push_rate;
    rc.events_first_push_window = config.events_first_push_window;
    rc.events_bulk_size = config.events_bulk_size;
    rc.events_queue_size = config.events_queue_size;
    if (config.events_queue_size == 0) {
        core::AddWarning(logs, "eventsQueueSize must be greater than 0, defaulting to " +
                                   std::to_string(CommonSettings{}.events_queue_size) + ".");
        rc.events_queue_size = CommonSettings{}.events_queue_size;
    }
}

void CopyNetwork(const CommonSettings& config, runtime::RuntimeConfig& rc) {
    rc.urls.sdk = config.urls.sdk;
    rc.urls.events = config.urls.events;
    rc.urls.auth = config.urls.auth;
    rc.urls.telemetry = config.urls.telemetry;
    rc.urls.streaming = config.urls.streaming;
    rc.connect_timeout = config.connection_timeout;
    rc.read_timeout = config.read_timeout.value_or(config.connection_timeout);
    if (config.proxy) {
        rc.proxy = runtime::ProxyConfig{config.proxy->url, config.proxy->basic_auth, config.proxy->bearer_token};
    }
    rc.tls.ca_pem = config.tls.ca_pem;
    rc.tls.client_identity_pem = config.tls.client_identity_pem;
    rc.tls.pinned_public_keys = config.tls.pinned_public_keys;
    // A pin that cannot be applied would leave its host unpinned: refuse it here, before anything starts.
    if (const auto problem = runtime::PinConfigProblem(rc.tls)) {
        throw SdkError(SdkError::Kind::kStart, "factory instantiation: " + *problem);
    }
    rc.header_hook = config.header_hook;
}

void ApplyFlagSets(const CommonSettings& config, runtime::RuntimeConfig& rc, core::Logs& logs, bool consumer) {
    if (!config.flag_filter) return;
    auto& init = rc.telemetry_init;
    const auto& sets = config.flag_filter->sets();
    std::vector<core::Input> items;
    for (const auto& s : sets) items.push_back(core::Input::string(s));
    auto valid = core::ValidateFlagSets(logs, core::Input::List(std::move(items)), "SDK Config");
    init.flag_sets_total = sets.size();
    init.flag_sets_invalid = sets.size() > valid.size() ? sets.size() - valid.size() : 0;
    if (consumer) {
        core::AddWarning(logs,
                         "config: FlagSets filter is not applicable for Consumer modes where the SDK does keep "
                         "rollout data in sync. FlagSet filter was discarded.");
    } else {
        rc.flag_sets_filter = std::move(valid);
    }
}

// What the telemetry init report says about the configuration.
void DescribeForTelemetry(const CommonSettings& config, runtime::RuntimeConfig& rc) {
    auto& init = rc.telemetry_init;
    const ServiceUrls defaults;
    init.sdk_url_overridden = config.urls.sdk != defaults.sdk;
    init.events_url_overridden = config.urls.events != defaults.events;
    init.auth_url_overridden = config.urls.auth != defaults.auth;
    init.streaming_url_overridden = config.urls.streaming != defaults.streaming;
    init.telemetry_url_overridden = config.urls.telemetry != defaults.telemetry;
    init.impression_listener = static_cast<bool>(config.impression_listener);
}

core::FallbackTreatmentsConfig SanitizedFallbacks(const CommonSettings& config, core::Logs& logs) {
    core::FallbackTreatmentsConfig fallback;
    if (config.fallback_treatments.global) {
        fallback.global = core::FallbackTreatment{config.fallback_treatments.global->treatment,
                                                  config.fallback_treatments.global->config};
    }
    for (const auto& [flag, t] : config.fallback_treatments.by_flag) {
        fallback.by_flag.emplace(flag, core::FallbackTreatment{t.treatment, t.config});
    }
    auto [clean, warnings] = fallback.sanitized();
    for (auto& w : warnings) core::AddWarning(logs, std::move(w));
    return std::move(clean);
}

}  // namespace

Sanitized Sanitize(const Edition& edition, const CommonSettings& config, const ProductConfig& product,
                   const std::string& sdk_key, core::Logs& logs, bool consumer,
                   const std::optional<std::string>& device_key) {
    runtime::RuntimeConfig rc(sdk_key, edition.MakeFlavor(device_key), edition.sdk_version());
    CopyNetwork(config, rc);
    CopyRecording(config, rc, logs);
    rc.streaming_enabled = config.streaming_enabled;
    rc.labels_enabled = config.labels_enabled;
    rc.consent = config.user_consent == UserConsent::kGranted    ? runtime::Consent::kGranted
                 : config.user_consent == UserConsent::kDeclined ? runtime::Consent::kDeclined
                                                                 : runtime::Consent::kUnknown;
    rc.sync_enabled = config.sync_enabled;
    rc.retry_enabled = config.retry_enabled;
    rc.flush_timeout = config.flush_timeout;
    edition.Configure(config, product, rc, logs);
    // After the flavor is known: the client-side flavor keeps any positive impressions period.
    rc.impressions_refresh_rate = runtime::RuntimeConfig::SanitizeImpressionsRefreshRate(
        rc.impressions_mode, config.impressions_refresh_rate, *rc.flavor);
    rc.features_refresh_rate = config.features_refresh_rate.value_or(rc.flavor->DefaultPollRate());
    rc.segments_refresh_rate = config.segments_refresh_rate.value_or(rc.flavor->DefaultPollRate());
    ApplyFlagSets(config, rc, logs, consumer);
    DescribeForTelemetry(config, rc);
    return Sanitized{std::move(rc), SanitizedFallbacks(config, logs)};
}

core::FallbackTreatmentsConfig SanitizeFallbacks(const CommonSettings& config, core::Logs& logs) {
    return SanitizedFallbacks(config, logs);
}

}  // namespace detail
}  // namespace split
