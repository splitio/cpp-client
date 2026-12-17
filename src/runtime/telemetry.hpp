#ifndef SPLIT_RUNTIME_TELEMETRY_HPP_
#define SPLIT_RUNTIME_TELEMETRY_HPP_

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "core/client.hpp"
#include "core/json.hpp"
#include "runtime/config.hpp"
#include "runtime/http.hpp"

namespace split::runtime {

// Runtime telemetry, ported from `telemetry.rs` (Python `models/telemetry.py`).

// Streaming telemetry event types (`StreamingEventTypes`).
enum class StreamingEventType : std::int64_t {
    kConnectionEstablished = 0,
    kOccupancyPri = 10,
    kOccupancySec = 20,
    kStreamingStatus = 30,
    kSseConnectionError = 40,
    kTokenRefresh = 50,
    kAblyError = 60,
    kSyncModeUpdate = 70,
};

// Kind of definition applied straight from a notification (`UpdateFromSSE`).
// Memberships updates (client-side mode) are not part of the reported `ufs` counters.
enum class UpdateFromSse { kSplit, kRuleBasedSegment, kMemberships };

// `data` values of streaming telemetry events.
namespace event_data {
inline constexpr std::int64_t kStreamingEnabled = 0;
inline constexpr std::int64_t kStreamingDisabled = 1;
inline constexpr std::int64_t kStreamingPaused = 2;
inline constexpr std::int64_t kConnectionRequested = 0;
inline constexpr std::int64_t kConnectionNonRequested = 1;
inline constexpr std::int64_t kSyncModeStreaming = 0;
inline constexpr std::int64_t kSyncModePolling = 1;
}  // namespace event_data

// Telemetry the streaming subsystem produces.
struct PushTelemetry {
    enum class Kind { kStreaming, kTokenRefresh, kAuthRejection, kUpdateFromSse };
    Kind kind = Kind::kStreaming;
    StreamingEventType type = StreamingEventType::kConnectionEstablished;
    std::int64_t data = 0;
    std::int64_t timestamp = 0;
    UpdateFromSse update = UpdateFromSse::kSplit;
};

inline constexpr std::size_t kLatencyBuckets = 23;
inline constexpr std::array<std::int64_t, kLatencyBuckets> kBuckets = {
    1000,   1500,   2250,   3375,   5063,   7594,   11391,   17086,   25629,   38443,   57665,  86498,
    129746, 194620, 291929, 437894, 656841, 985261, 1477892, 2216838, 3325257, 4987885, 7481828};
inline constexpr std::size_t kMaxStreamingEvents = 20;
inline constexpr std::size_t kMaxTags = 10;

// `get_latency_bucket_index`: first bucket whose bound is at least `latency_us`.
std::size_t LatencyBucket(std::int64_t latency_us);
// The same bucket for a latency in milliseconds, converted to microseconds without overflow.
std::size_t LatencyBucketMs(std::int64_t latency_ms);

// Backend resource of an HTTP call (`HTTPExceptionsAndLatencies`).
enum class HttpResource { kSplit, kSegment, kImpression, kImpressionCount, kEvent, kTelemetry, kToken };
inline constexpr std::size_t kHttpResources = 7;

// Public operation whose latency and exceptions are reported. `Track` follows the eval methods.
struct Operation {
    bool track = false;
    core::Method method = core::Method::kTreatment;
    static Operation Eval(core::Method m) { return Operation{false, m}; }
    static Operation TrackCall() { return Operation{true, core::Method::kTreatment}; }
};
inline constexpr std::size_t kOperations = 9;

// Impressions and events counters (`CounterConstants`). Cumulative, never reset.
enum class Counter { kImpressionsQueued, kImpressionsDeduped, kImpressionsDropped, kEventsQueued, kEventsDropped };

// Storage sizes reported as `spC`, `seC` and `skC`.
struct StorageCounts {
    std::size_t flags = 0;
    std::size_t segments = 0;
    std::size_t segment_keys = 0;
};

using Buckets = std::array<std::int64_t, kLatencyBuckets>;

// In-memory telemetry storage (`InMemoryTelemetryStorage`). Every method takes one short lock,
// so evaluation threads record without waiting on I/O.
class TelemetryStorage {
public:
    void RecordCounter(Counter counter, std::int64_t amount);
    std::int64_t counter(Counter counter) const;
    void RecordLatency(Operation operation, std::int64_t latency_ms);
    void RecordException(Operation operation);
    void RecordSyncLatency(HttpResource resource, std::int64_t latency_ms);
    void RecordSuccessfulSync(HttpResource resource, std::int64_t timestamp_ms);
    void RecordSyncError(HttpResource resource, long status);
    // At most kMaxTags are kept until the next usage payload.
    void AddTag(const std::string& tag);
    void AddConfigTag(const std::string& tag);
    void RecordSessionLength(std::int64_t ms);
    void RecordBurTimeout();
    void RecordNotReadyUsage();
    void RecordReadyTime(std::int64_t ms);
    // Keeps at most kMaxStreamingEvents streaming events.
    void RecordPush(const PushTelemetry& event);

    // Records every request of `resource`: latency, last success, and HTTP errors.
    RequestObserver observer(HttpResource resource);

    // `metrics/usage` body. Latencies, exceptions, HTTP errors, tags, auth rejections, token
    // refreshes, streaming events and updates from SSE are reset; counters, last syncs and the
    // session length are kept.
    core::Json PopUsageStats(StorageCounts storage);

    // `metrics/config` body (`TelemetryConfig.get_stats` plus the config tags).
    core::Json ConfigStats(const RuntimeConfig& config);

private:
    mutable std::mutex mutex_;
    std::array<std::int64_t, 5> counters_{};
    std::array<Buckets, kOperations> method_latencies_{};
    std::array<std::int64_t, kOperations> method_exceptions_{};
    std::array<Buckets, kHttpResources> http_latencies_{};
    std::array<std::map<std::string, std::int64_t>, kHttpResources> http_errors_{};
    std::array<std::int64_t, kHttpResources> last_sync_{};
    std::int64_t auth_rejections_ = 0;
    std::int64_t token_refreshes_ = 0;
    std::vector<std::tuple<std::int64_t, std::int64_t, std::int64_t>> streaming_events_;
    std::vector<std::string> tags_;
    std::vector<std::string> config_tags_;
    std::array<std::int64_t, 2> update_from_sse_{};
    std::int64_t session_length_ = 0;
    std::int64_t bur_timeouts_ = 0;
    std::int64_t not_ready_usage_ = 0;
    std::int64_t time_until_ready_ = 0;
};

}  // namespace split::runtime

#endif
