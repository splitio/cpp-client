#include "runtime/telemetry.hpp"
#include "runtime/flavor.hpp"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <utility>

namespace split::runtime {

namespace {

constexpr std::array<const char*, kHttpResources> kResourceKeys = {"sp", "se", "im", "ic", "ev", "te", "to"};
constexpr std::array<const char*, kOperations> kOperationKeys = {"t",   "ts",  "tc",   "tcs", "tf",
                                                                 "tfs", "tcf", "tcfs", "tr"};

std::size_t Index(Operation op) {
    if (op.track) return 8;
    switch (op.method) {
        case core::Method::kTreatment: return 0;
        case core::Method::kTreatments: return 1;
        case core::Method::kTreatmentWithConfig: return 2;
        case core::Method::kTreatmentsWithConfig: return 3;
        case core::Method::kTreatmentsByFlagSet: return 4;
        case core::Method::kTreatmentsByFlagSets: return 5;
        case core::Method::kTreatmentsWithConfigByFlagSet: return 6;
        case core::Method::kTreatmentsWithConfigByFlagSets: return 7;
        // Configs report no telemetry; this only keeps the switch complete.
        case core::Method::kConfig:
        case core::Method::kAiConfig: return 2;
    }
    return 0;
}

std::size_t Index(HttpResource r) { return static_cast<std::size_t>(r); }

std::int64_t Secs(Millis m) { return static_cast<std::int64_t>(m.count() / 1000); }

std::int64_t MillisToMicros(std::int64_t ms) {
    constexpr auto kLimit = std::numeric_limits<std::int64_t>::max() / 1000;
    if (ms > kLimit) return std::numeric_limits<std::int64_t>::max();
    if (ms < -kLimit) return std::numeric_limits<std::int64_t>::min();
    return ms * 1000;
}

bool EnvSet(const char* name) {
    const char* v = std::getenv(name);
    return v != nullptr;
}

}  // namespace

std::size_t LatencyBucket(std::int64_t latency_us) {
    const auto it = std::lower_bound(kBuckets.begin(), kBuckets.end(), latency_us);
    return std::min<std::size_t>(static_cast<std::size_t>(it - kBuckets.begin()), kLatencyBuckets - 1);
}

void TelemetryStorage::RecordCounter(Counter counter, std::int64_t amount) {
    std::lock_guard<std::mutex> lock(mutex_);
    counters_[static_cast<std::size_t>(counter)] += amount;
}

std::int64_t TelemetryStorage::counter(Counter counter) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return counters_[static_cast<std::size_t>(counter)];
}

void TelemetryStorage::RecordLatency(Operation operation, std::int64_t latency_ms) {
    std::lock_guard<std::mutex> lock(mutex_);
    ++method_latencies_[Index(operation)][LatencyBucket(MillisToMicros(latency_ms))];
}

void TelemetryStorage::RecordException(Operation operation) {
    std::lock_guard<std::mutex> lock(mutex_);
    ++method_exceptions_[Index(operation)];
}

void TelemetryStorage::RecordSyncLatency(HttpResource resource, std::int64_t latency_ms) {
    std::lock_guard<std::mutex> lock(mutex_);
    ++http_latencies_[Index(resource)][LatencyBucket(MillisToMicros(latency_ms))];
}

void TelemetryStorage::RecordSuccessfulSync(HttpResource resource, std::int64_t timestamp_ms) {
    std::lock_guard<std::mutex> lock(mutex_);
    last_sync_[Index(resource)] = timestamp_ms;
}

void TelemetryStorage::RecordSyncError(HttpResource resource, long status) {
    std::lock_guard<std::mutex> lock(mutex_);
    ++http_errors_[Index(resource)][std::to_string(status)];
}

void TelemetryStorage::AddTag(const std::string& tag) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (tags_.size() < kMaxTags) tags_.push_back(tag);
}

void TelemetryStorage::AddConfigTag(const std::string& tag) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (config_tags_.size() < kMaxTags) config_tags_.push_back(tag);
}

void TelemetryStorage::RecordSessionLength(std::int64_t ms) {
    std::lock_guard<std::mutex> lock(mutex_);
    session_length_ = ms;
}

void TelemetryStorage::RecordBurTimeout() {
    std::lock_guard<std::mutex> lock(mutex_);
    ++bur_timeouts_;
}

void TelemetryStorage::RecordNotReadyUsage() {
    std::lock_guard<std::mutex> lock(mutex_);
    ++not_ready_usage_;
}

void TelemetryStorage::RecordReadyTime(std::int64_t ms) {
    std::lock_guard<std::mutex> lock(mutex_);
    time_until_ready_ = ms;
}

void TelemetryStorage::RecordPush(const PushTelemetry& event) {
    std::lock_guard<std::mutex> lock(mutex_);
    switch (event.kind) {
        case PushTelemetry::Kind::kStreaming:
            if (streaming_events_.size() < kMaxStreamingEvents) {
                streaming_events_.emplace_back(static_cast<std::int64_t>(event.type), event.data, event.timestamp);
            }
            break;
        case PushTelemetry::Kind::kTokenRefresh: ++token_refreshes_; break;
        case PushTelemetry::Kind::kAuthRejection: ++auth_rejections_; break;
        case PushTelemetry::Kind::kUpdateFromSse:
            if (event.update == UpdateFromSse::kSplit)
                ++update_from_sse_[0];
            else if (event.update == UpdateFromSse::kRuleBasedSegment)
                ++update_from_sse_[1];
            break;
    }
}

RequestObserver TelemetryStorage::observer(HttpResource resource) {
    return [this, resource](long status, std::int64_t latency_ms, std::int64_t end_ms) {
        RecordSyncLatency(resource, latency_ms);
        if (status >= 200 && status < 300) {
            RecordSuccessfulSync(resource, end_ms);
        } else {
            RecordSyncError(resource, status);
        }
    };
}

core::Json TelemetryStorage::PopUsageStats(StorageCounts storage) {
    std::lock_guard<std::mutex> lock(mutex_);
    core::Json last = core::Json::object(), errors = core::Json::object(), latencies = core::Json::object();
    for (std::size_t r = 0; r < kHttpResources; ++r) {
        last[kResourceKeys[r]] = last_sync_[r];
        errors[kResourceKeys[r]] = http_errors_[r];
        latencies[kResourceKeys[r]] = http_latencies_[r];
    }
    core::Json mexc = core::Json::object(), mlat = core::Json::object();
    for (std::size_t o = 0; o < kOperations; ++o) {
        mexc[kOperationKeys[o]] = method_exceptions_[o];
        mlat[kOperationKeys[o]] = method_latencies_[o];
    }
    core::Json streaming = core::Json::array();
    for (const auto& [e, d, t] : streaming_events_) streaming.push_back({{"e", e}, {"d", d}, {"t", t}});
    core::Json body = {
        {"spC", storage.flags},
        {"seC", storage.segments},
        {"skC", storage.segment_keys},
        {"iQ", counters_[0]},
        {"iDe", counters_[1]},
        {"iDr", counters_[2]},
        {"eQ", counters_[3]},
        {"eD", counters_[4]},
        {"lS", last},
        {"ufs", {{"sp", update_from_sse_[0]}, {"rbs", update_from_sse_[1]}}},
        {"t", tags_},
        {"hE", errors},
        {"hL", latencies},
        {"aR", auth_rejections_},
        {"tR", token_refreshes_},
        {"sE", streaming},
        {"sL", session_length_},
        {"mE", mexc},
        {"mL", mlat},
    };
    http_latencies_ = {};
    http_errors_ = {};
    method_latencies_ = {};
    method_exceptions_ = {};
    update_from_sse_ = {};
    tags_.clear();
    auth_rejections_ = 0;
    token_refreshes_ = 0;
    streaming_events_.clear();
    return body;
}

core::Json TelemetryStorage::ConfigStats(const RuntimeConfig& config) {
    std::lock_guard<std::mutex> lock(mutex_);
    const TelemetryInit& init = config.telemetry_init;
    const int mode = config.impressions_mode == core::ImpressionsMode::kOptimized ? 0
                     : config.impressions_mode == core::ImpressionsMode::kDebug   ? 1
                                                                                  : 2;
    const bool http_proxy = config.proxy.has_value() || EnvSet("HTTPS_PROXY") || EnvSet("https_proxy");
    core::Json body = {
        {"bT", bur_timeouts_},
        {"nR", not_ready_usage_},
        {"tR", time_until_ready_},
        {"oM", 0},
        {"sT", "memory"},
        {"sE", config.streaming_enabled},
        {"rR",
         {{"sp", Secs(config.features_refresh_rate)},
          {config.flavor->SegmentsRateField(), Secs(config.segments_refresh_rate)},
          {"im", Secs(config.impressions_refresh_rate)},
          {"ev", Secs(config.events_push_rate)},
          {"te", Secs(config.metrics_refresh_rate)}}},
        {"uO",
         {{"s", init.sdk_url_overridden},
          {"e", init.events_url_overridden},
          {"a", init.auth_url_overridden},
          {"st", init.streaming_url_overridden},
          {"t", init.telemetry_url_overridden}}},
        {"iQ", config.impressions_queue_size},
        {"eQ", config.events_queue_size},
        {"iM", mode},
        {"iL", init.impression_listener},
        {"hp", http_proxy},
        {"aF", init.active_factories},
        {"rF", init.redundant_factories},
        {"fsT", init.flag_sets_total},
        {"fsI", init.flag_sets_invalid},
        {"t", config_tags_},
    };
    config_tags_.clear();
    return body;
}

}  // namespace split::runtime
