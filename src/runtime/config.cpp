#include "runtime/config.hpp"

#include <algorithm>

#include "runtime/flavor.hpp"
#include "split/version.hpp"

namespace split::runtime {

ServiceUrls ServiceUrls::FromSplitProxy(std::string_view base) {
    while (!base.empty() && base.back() == '/') base.remove_suffix(1);
    const std::string root(base);
    ServiceUrls urls;
    urls.sdk = root + "/api";
    urls.events = root + "/api";
    urls.auth = root + "/api";
    urls.telemetry = root + "/api";
    urls.streaming = root;
    return urls;
}

RuntimeConfig::RuntimeConfig(std::string key, std::shared_ptr<const Flavor> product, std::string version)
    : sdk_key(std::move(key)), sdk_version(std::move(version)), flavor(std::move(product)) {}

namespace {

struct ImpressionsRates {
    Millis fallback;
    Millis minimum;
};

ImpressionsRates ImpressionsRatesFor(core::ImpressionsMode mode) {
    if (mode == core::ImpressionsMode::kDebug) return {Millis(60'000), Millis(1000)};
    return {Millis(300'000), Millis(60'000)};
}

}  // namespace

void UsePositiveRate(Millis& rate, Millis fallback, const char* name, const Logger& logger) {
    if (rate > Millis(0)) {
        rate = ClampDuration(rate);
        return;
    }
    logger.Warning(std::string(name) + " must be greater than 0, defaulting to " + std::to_string(fallback.count()) +
                   " ms.");
    rate = fallback;
}

Millis RuntimeConfig::SanitizeImpressionsRefreshRate(core::ImpressionsMode mode, std::optional<Millis> requested) {
    const ImpressionsRates rates = ImpressionsRatesFor(mode);
    if (!requested || *requested <= Millis(0)) return rates.fallback;
    return std::max(*requested, rates.minimum);
}

Millis RuntimeConfig::SanitizeImpressionsRefreshRate(core::ImpressionsMode mode, std::optional<Millis> requested,
                                                     const Flavor& flavor) {
    if (flavor.EnforcesRateMinimums()) return SanitizeImpressionsRefreshRate(mode, requested);
    if (!requested || *requested <= Millis(0)) return ImpressionsRatesFor(mode).fallback;
    return *requested;
}

void RuntimeConfig::NormalizeRates() {
    UsePositiveRate(features_refresh_rate, flavor->DefaultPollRate(), "featuresRefreshRate", logger);
    UsePositiveRate(segments_refresh_rate, flavor->DefaultPollRate(), "segmentsRefreshRate", logger);
    UsePositiveRate(impressions_refresh_rate, ImpressionsRatesFor(impressions_mode).fallback, "impressionsRefreshRate",
                    logger);
    UsePositiveRate(events_push_rate, kDefaultEventsPushRate, "eventsPushRate", logger);
    UsePositiveRate(metrics_refresh_rate, kDefaultMetricsRefreshRate, "metricsRefreshRate", logger);
    UsePositiveRate(impressions_count_refresh_rate, kDefaultImpressionsCountRefreshRate, "impressionsCountRefreshRate",
                    logger);
    UsePositiveRate(unique_keys_refresh_rate, kDefaultUniqueKeysRefreshRate, "uniqueKeysRefreshRate", logger);
    UsePositiveRate(unique_keys_clear_rate, kDefaultUniqueKeysClearRate, "uniqueKeysClearRate", logger);
    // Durations that are not periods, kept below kMaxDuration so deadline arithmetic cannot wrap.
    for (Millis* d : {&connect_timeout, &read_timeout, &events_first_push_window, &flush_timeout}) {
        *d = ClampDuration(*d);
    }
}

std::string MaskKey(std::string_view key) {
    // Count UTF-8 code points, as Rust counts chars.
    std::vector<std::size_t> starts;
    for (std::size_t i = 0; i < key.size(); ++i) {
        if ((static_cast<unsigned char>(key[i]) & 0xC0) != 0x80) starts.push_back(i);
    }
    if (starts.size() <= 4) return "****";
    return "****" + std::string(key.substr(starts[starts.size() - 4]));
}

std::int64_t NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

}  // namespace split::runtime
