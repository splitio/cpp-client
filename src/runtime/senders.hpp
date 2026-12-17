#ifndef SPLIT_RUNTIME_SENDERS_HPP_
#define SPLIT_RUNTIME_SENDERS_HPP_

#include <cstddef>
#include <string>
#include <vector>

#include "core/client.hpp"
#include "core/impressions.hpp"
#include "core/json.hpp"
#include "runtime/api.hpp"
#include "runtime/http.hpp"
#include "runtime/telemetry.hpp"

namespace split::runtime {

// Impressions, events and telemetry endpoints, ported from `senders.rs` (Python
// `api/impressions.py`, `api/events.py`, `api/telemetry.py`).

// Maximum keys per `keys/ss` post (`_UNIQUE_KEYS_MAX_BULK_SIZE`).
inline constexpr std::size_t kUniqueKeysMaxBulkSize = 5000;

// `_build_bulk`: impressions grouped by feature, features sorted, order kept within a feature.
// `properties` is present only when set.
core::Json ImpressionsBulk(const std::vector<core::Impression>& impressions);

// `_build_counters`.
core::Json CountersBulk(const std::vector<core::CountPerFeature>& counts);

// `EventsAPIBase._build_bulk`.
core::Json EventsBulk(const std::vector<core::Event>& events);

// One body per bulk of at most `max_bulk_size` keys. Features and keys are sorted.
std::vector<core::Json> UniqueKeysBulks(core::UniqueKeysTracker::Keys cache, std::size_t max_bulk_size);

// `ImpressionsMode.name`, sent as `SplitSDKImpressionsMode`.
const char* ModeName(core::ImpressionsMode mode);

// Posts to the events and telemetry services. Every call throws ApiError on failure.
class Senders {
public:
    Senders(const HttpClient& http, TelemetryStorage& telemetry, const RuntimeConfig& config,
            const SdkMetadata& metadata);

    void impressions(const std::vector<core::Impression>& impressions) const;  // testImpressions/bulk
    void Counts(const std::vector<core::CountPerFeature>& counts) const;       // testImpressions/count
    void Events(const std::vector<core::Event>& events) const;                 // events/bulk
    void UniqueKeys(const core::Json& body) const;                             // v1/keys/ss, v1/keys/cs on a device
    void config(const core::Json& body) const;                                 // v1/metrics/config
    void Usage(const core::Json& body) const;                                  // v1/metrics/usage

private:
    HttpClient events_http_;
    HttpClient impressions_http_;
    HttpClient counts_http_;
    HttpClient telemetry_http_;
    std::string events_base_;
    std::string telemetry_base_;
    const char* unique_keys_path_;
    Headers metadata_;
    Headers impressions_headers_;
};

}  // namespace split::runtime

#endif
