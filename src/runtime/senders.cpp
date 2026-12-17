#include "runtime/senders.hpp"
#include "runtime/flavor.hpp"

#include <algorithm>
#include <utility>

namespace split::runtime {

namespace {

template <typename T>
core::Json OptionalJson(const std::optional<T>& v) {
    return v ? core::Json(*v) : core::Json();
}

void Post(const HttpClient& http, const std::string& base, const char* path, const core::Json& body,
          const Headers& headers) {
    HttpResponse response;
    try {
        // Invalid UTF-8 in a caller-supplied key becomes U+FFFD instead of failing the bulk.
        response = http.Post(base, path, body.dump(-1, ' ', false, core::Json::error_handler_t::replace), headers);
    } catch (const HttpError& e) {
        throw ApiError(std::nullopt, e.what());
    }
    // The status and the path, never the body: it can echo user data, and the caller logs this error.
    if (response.status < 200 || response.status >= 300)
        throw ApiError(response.status, std::string(path) + " request failed");
}

using FeatureKeys = std::pair<std::string, std::vector<std::string>>;

core::Json Format(const std::vector<FeatureKeys>& bulk) {
    core::Json keys = core::Json::array();
    for (const auto& [f, ks] : bulk) keys.push_back({{"f", f}, {"ks", ks}});
    return {{"keys", keys}};
}

}  // namespace

core::Json ImpressionsBulk(const std::vector<core::Impression>& impressions) {
    std::vector<const core::Impression*> sorted;
    sorted.reserve(impressions.size());
    for (const auto& i : impressions) sorted.push_back(&i);
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const core::Impression* a, const core::Impression* b) { return a->feature < b->feature; });
    core::Json bulk = core::Json::array();
    for (const core::Impression* imp : sorted) {
        core::Json item = {
            {"k", imp->key_name}, {"t", imp->treatment}, {"m", imp->time}, {"r", OptionalJson(imp->label)}};
        // An impression made before the client was ready has no change number: leave `c` out, as the Dart SDK does.
        if (imp->change_number) item["c"] = *imp->change_number;
        item["b"] = OptionalJson(imp->bucketing_key);
        item["pt"] = OptionalJson(imp->previous_time);
        if (imp->properties) item["properties"] = *imp->properties;
        if (bulk.empty() || bulk.back()["f"] != imp->feature) {
            bulk.push_back({{"f", imp->feature}, {"i", core::Json::array()}});
        }
        bulk.back()["i"].push_back(std::move(item));
    }
    return bulk;
}

core::Json CountersBulk(const std::vector<core::CountPerFeature>& counts) {
    core::Json pf = core::Json::array();
    for (const auto& c : counts) pf.push_back({{"f", c.feature}, {"m", c.time_frame}, {"rc", c.count}});
    return {{"pf", pf}};
}

core::Json EventsBulk(const std::vector<core::Event>& events) {
    core::Json out = core::Json::array();
    for (const auto& e : events) {
        out.push_back({{"key", e.key},
                       {"trafficTypeName", e.traffic_type_name},
                       {"eventTypeId", e.event_type_id},
                       {"value", OptionalJson(e.value)},
                       {"timestamp", e.timestamp},
                       {"properties", OptionalJson(e.properties)}});
    }
    return out;
}

std::vector<core::Json> UniqueKeysBulks(core::UniqueKeysTracker::Keys cache, std::size_t max_bulk_size) {
    max_bulk_size = std::max<std::size_t>(max_bulk_size, 1);
    std::vector<FeatureKeys> features;
    std::size_t total = 0;
    for (auto& [feature, keys] : cache) {
        if (keys.empty()) continue;
        std::vector<std::string> sorted(keys.begin(), keys.end());
        std::sort(sorted.begin(), sorted.end());
        total += sorted.size();
        features.emplace_back(feature, std::move(sorted));
    }
    std::sort(features.begin(), features.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    if (total == 0) return {};
    if (total <= max_bulk_size) return {Format(features)};
    std::vector<core::Json> bulks;
    std::vector<FeatureKeys> bulk;
    // Features are packed into bulks of at most `max_bulk_size` keys; only a feature larger than that on its own is
    // split. (Python never resets its running count, so after the first full bulk it posts every feature alone.)
    std::size_t size = 0;
    for (auto& [feature, keys] : features) {
        if (keys.size() > max_bulk_size) {
            if (!bulk.empty()) bulks.push_back(Format(std::exchange(bulk, {})));
            size = 0;
            for (std::size_t i = 0; i < keys.size(); i += max_bulk_size) {
                const std::size_t end = std::min(keys.size(), i + max_bulk_size);
                bulks.push_back(Format({{feature, std::vector<std::string>(keys.begin() + i, keys.begin() + end)}}));
            }
            continue;
        }
        if (size + keys.size() > max_bulk_size) {
            bulks.push_back(Format(std::exchange(bulk, {})));
            size = 0;
        }
        size += keys.size();
        bulk.emplace_back(feature, std::move(keys));
    }
    if (!bulk.empty()) bulks.push_back(Format(bulk));
    return bulks;
}

const char* ModeName(core::ImpressionsMode mode) {
    switch (mode) {
        case core::ImpressionsMode::kOptimized: return "OPTIMIZED";
        case core::ImpressionsMode::kDebug: return "DEBUG";
        case core::ImpressionsMode::kNone: return "NONE";
    }
    return "OPTIMIZED";
}

Senders::Senders(const HttpClient& http, TelemetryStorage& telemetry, const RuntimeConfig& config,
                 const SdkMetadata& metadata)
    : events_http_(http.Observed(telemetry.observer(HttpResource::kEvent))),
      impressions_http_(http.Observed(telemetry.observer(HttpResource::kImpression))),
      counts_http_(http.Observed(telemetry.observer(HttpResource::kImpressionCount))),
      telemetry_http_(http.Observed(telemetry.observer(HttpResource::kTelemetry))),
      events_base_(config.urls.events),
      telemetry_base_(config.urls.telemetry),
      unique_keys_path_(config.flavor->UniqueKeys().Path()),
      metadata_(metadata.headers()),
      impressions_headers_(metadata_) {
    impressions_headers_.emplace_back("SplitSDKImpressionsMode", ModeName(config.impressions_mode));
}

void Senders::impressions(const std::vector<core::Impression>& impressions) const {
    Post(impressions_http_, events_base_, "testImpressions/bulk", ImpressionsBulk(impressions), impressions_headers_);
}

void Senders::Counts(const std::vector<core::CountPerFeature>& counts) const {
    Post(counts_http_, events_base_, "testImpressions/count", CountersBulk(counts), impressions_headers_);
}

void Senders::Events(const std::vector<core::Event>& events) const {
    Post(events_http_, events_base_, "events/bulk", EventsBulk(events), metadata_);
}

void Senders::UniqueKeys(const core::Json& body) const {
    Post(telemetry_http_, telemetry_base_, unique_keys_path_, body, metadata_);
}

void Senders::config(const core::Json& body) const {
    Post(telemetry_http_, telemetry_base_, "v1/metrics/config", body, metadata_);
}

void Senders::Usage(const core::Json& body) const {
    Post(telemetry_http_, telemetry_base_, "v1/metrics/usage", body, metadata_);
}

}  // namespace split::runtime
