#ifndef SPLIT_SERVER_SIDE_CONSUMER_HPP_
#define SPLIT_SERVER_SIDE_CONSUMER_HPP_

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/client.hpp"
#include "core/impressions.hpp"
#include "core/model.hpp"
#include "runtime/config.hpp"
#include "runtime/http.hpp"
#include "runtime/local_backend.hpp"
#include "runtime/log_throttle.hpp"
#include "runtime/status.hpp"
#include "runtime/storage.hpp"
#include "runtime/sync.hpp"
#include "runtime/telemetry.hpp"

namespace split::runtime {

// Consumer mode, ported from `consumer/mod.rs`, `format.rs` and `view.rs`: flags, segments and
// rule-based segments are read from a shared store that the Split Synchronizer fills, and
// impressions, events, counts, unique keys and telemetry are written back for it to deliver
// (Python `storage/redis.py`, `storage/pluggable.py`, `PipelinedRecorder`). Reads and writes
// run on the caller's thread.

// One write. List and counter keys get a one-hour TTL when the write created them.
struct Write {
    enum class Kind {
        kImpressions,       // SPLITIO.impressions, one JSON entry each
        kEvents,            // SPLITIO.events
        kUniqueKeys,        // SPLITIO.uniquekeys, one JSON entry per feature
        kImpressionCounts,  // SPLITIO.impressions.count, feature::timeframe fields
        kLatency,           // SPLITIO.telemetry.latencies, version/name/ip/method/bucket field
        kException,         // SPLITIO.telemetry.exceptions, version/name/ip/method field
        kInitConfig,        // SPLITIO.telemetry.init, version/name/ip field
    };
    Kind kind = Kind::kImpressions;
    std::vector<std::string> items;
    std::vector<std::pair<std::string, std::int64_t>> counts;
    std::string field;
    std::string value;
};

inline constexpr std::int64_t kKeyTtlSeconds = 3600;

// The shared store as consumer mode sees it. Every method throws StoreError.
class ConsumerBackend {
public:
    virtual ~ConsumerBackend() = default;
    // "redis" or "pluggable", reported in the telemetry init payload.
    virtual const char* StorageType() const = 0;
    // Flags by name; missing or unparseable ones are nullopt.
    virtual std::vector<std::optional<core::Flag>> Flags(const std::vector<std::string>& names) = 0;
    virtual std::vector<std::optional<core::RuleBasedSegment>> RuleBasedSegments(
        const std::vector<std::string>& names) = 0;
    // Whether `key` belongs to each of `segments`.
    virtual std::vector<bool> SegmentMemberships(const std::vector<std::string>& segments, const std::string& key) = 0;
    // Names of the flags in any of `sets`.
    virtual std::vector<std::string> FlagSetMembers(const std::vector<std::string>& sets) = 0;
    virtual std::int64_t TrafficTypeCount(const std::string& traffic_type) = 0;
    virtual std::vector<std::string> FlagNames() = 0;
    // Applies `writes` together: all or nothing where the store supports it. Throws StoreError
    // when nothing was stored, UncertainWriteError when part or all of it may have been.
    virtual void write(const std::vector<Write>& writes) = 0;
    virtual void Ping() = 0;
};

// A stored flag or rule-based segment; logs and returns nullopt when it is invalid.
std::optional<core::Flag> ParseStoredFlag(const std::string& raw, const Logger& logger);
std::optional<core::RuleBasedSegment> ParseStoredRuleBasedSegment(const std::string& raw, const Logger& logger);

// Names referenced by definitions, for prefetching.
NameSet FlagDependencies(const core::Flag& flag);
NameSet RuleBasedSegmentNames(const core::Flag& flag);
NameSet RuleBasedSegmentNames(const core::RuleBasedSegment& segment);

// Payloads written for the Synchronizer, byte for byte as Python's json.dumps produces them.
struct Metadata {
    SdkMetadata sdk;

    std::string Wrapper() const;
    // version/name/ip, the telemetry hash field prefix.
    std::string Field() const;
    std::string impression(const core::Impression& i) const;
    std::string event(const core::Event& e) const;
    std::string LatencyField(Operation operation, std::int64_t latency_ms) const;
    std::string ExceptionField(Operation operation) const;
    std::string InitConfig(std::size_t active, std::size_t redundant, const std::string& storage_type) const;
};

// MethodExceptionsAndLatencies values.
const char* MethodValue(Operation operation);
// One {"f", "ks"} entry per feature; features and keys sorted.
std::vector<std::string> UniqueKeysEntries(const core::UniqueKeysTracker::Keys& uniques);
// feature::timeframe fields.
std::vector<std::pair<std::string, std::int64_t>> CountFields(const std::vector<core::CountPerFeature>& counts);

class ConsumerView;

// Shared read access to the store, with the optional local cache of flags and traffic types
// (Python redisLocalCacheEnabled: entries live `ttl`, at most 100 are kept).
class ConsumerStorage {
public:
    ConsumerStorage(std::shared_ptr<ConsumerBackend> backend, std::optional<Millis> local_cache_ttl, Logger logger);

    const std::shared_ptr<ConsumerBackend>& backend() const noexcept { return backend_; }
    const Logger& logger() const noexcept { return logger_; }
    // Logs a failed storage read as one Error carrying the cause. Every SDK call can hit the same failure while the
    // store is down, so each distinct message is written at most once per 10 s with a count of the ones left out.
    void LogReadError(const std::string& message, const std::exception& e) const;
    // A view for one SDK call.
    std::unique_ptr<ConsumerView> View() const;
    // Every stored flag (manager splits). Throws StoreError.
    std::vector<core::Flag> AllFlags() const;
    std::vector<std::string> FlagNames() const;

    std::vector<std::shared_ptr<const core::Flag>> FetchFlags(const std::vector<std::string>& names) const;
    std::optional<bool> CachedTrafficType(const std::string& name) const;
    void CacheTrafficType(const std::string& name, bool found) const;

private:
    template <typename T>
    struct Cache {
        std::unordered_map<std::string, std::pair<std::chrono::steady_clock::time_point, T>> entries;
    };
    template <typename T>
    std::optional<T> Get(Cache<T>& cache, const std::string& key) const;
    template <typename T>
    void Put(Cache<T>& cache, const std::string& key, T value) const;

    std::shared_ptr<ConsumerBackend> backend_;
    std::optional<Millis> ttl_;
    Logger logger_;
    mutable std::mutex mutex_;
    mutable Cache<std::shared_ptr<const core::Flag>> flags_;
    mutable Cache<bool> traffic_types_;
    mutable std::mutex throttles_mutex_;
    mutable std::map<std::string, LogThrottle> read_error_throttles_;
};

// One call's data. prefetch reads the flags, their dependencies, rule-based segments and the
// key's segment memberships in a few batched reads; the evaluation then runs in memory. Read
// errors are logged and behave like missing data, as in Python.
class ConsumerView : public core::ClientData {
public:
    explicit ConsumerView(const ConsumerStorage& storage) : storage_(storage) {}

    const core::Flag* flag(std::string_view name) const override;
    const core::RuleBasedSegment* rule_based_segment(std::string_view name) const override;
    bool SegmentContains(std::string_view segment, std::string_view key) const override;
    std::vector<std::string> FlagNamesBySets(const std::vector<std::string>& flag_sets) const override;
    bool TrafficTypeExists(std::string_view traffic_type) const override;
    // Reads once per view; later calls keep the first result.
    void Prefetch(std::optional<std::string_view> key, const std::vector<std::string>& flags) const override;

private:
    struct Prefetched {
        std::optional<std::string> key;
        std::unordered_map<std::string, std::shared_ptr<const core::Flag>> flags;
        std::unordered_map<std::string, core::RuleBasedSegment> rule_based_segments;
        NameSet member_of;
    };
    void Load(std::optional<std::string_view> key, const std::vector<std::string>& names) const;

    const ConsumerStorage& storage_;
    mutable std::optional<Prefetched> data_;
};

// Outcome of a recorder write.
enum class WriteResult {
    kStored,
    // Nothing was stored.
    kFailed,
    // Part or all of it may have been stored; it is not written again.
    kUncertain,
};

// Consumer-mode recording (PipelinedRecorder). Impressions and events are written on the
// caller's thread with their latency; a write that failed without storing anything is retried
// once, then dropped, counted and logged. A write that may have been stored in part is never
// retried, so delivery is at most once in that case, not exactly once. Counts and unique keys
// are aggregated in memory and written by the background thread.
class ConsumerRecorder {
public:
    ConsumerRecorder(std::shared_ptr<ConsumerBackend> backend, Metadata metadata, core::ImpressionsMode mode,
                     Logger logger);

    const std::shared_ptr<TelemetryStorage>& telemetry() const noexcept { return telemetry_; }
    std::vector<core::Impression> RecordTreatment(Operation operation, std::int64_t latency_ms,
                                                  std::vector<core::DecoratedImpression> impressions);
    bool RecordEvent(const core::Event& event, std::int64_t latency_ms);
    void RecordException(Operation operation);
    // Write counts or unique keys; when nothing was stored they are kept for the next run, when
    // part may have been stored they are dropped.
    bool FlushCounts();
    bool FlushUniqueKeys();
    void ClearUniqueKeysFilter();
    WriteResult write(const std::vector<Write>& writes, const std::string& what);
    const Metadata& metadata() const noexcept { return metadata_; }
    const std::shared_ptr<ConsumerBackend>& backend() const noexcept { return backend_; }
    // Called when the unique-keys tracker is full, so the background thread flushes early.
    std::function<void()> on_unique_keys_full;

private:
    std::shared_ptr<ConsumerBackend> backend_;
    Metadata metadata_;
    Logger logger_;
    std::shared_ptr<TelemetryStorage> telemetry_;
    std::mutex manager_mutex_;
    core::ImpressionsManager manager_;
    std::mutex counter_mutex_;
    core::Counter counter_;
    std::mutex unique_keys_mutex_;
    core::UniqueKeysTracker unique_keys_;
};

// Consumer-mode counterpart of Runtime: owns the store, the recorder and the background thread
// that waits for the store to answer a PING (readiness), writes the telemetry init payload once,
// then writes counts and unique keys periodically and on stop.
class Consumer {
public:
    using ReadyCallback = std::function<void()>;

    // A local cache TTL enables the local cache of flag and traffic type reads.
    Consumer(RuntimeConfig config, std::shared_ptr<ConsumerBackend> backend, std::optional<Millis> local_cache_ttl);
    ~Consumer();
    Consumer(const Consumer&) = delete;
    Consumer& operator=(const Consumer&) = delete;

    void OnReady(ReadyCallback callback);
    const ConsumerStorage& storage() const noexcept { return *storage_; }
    const std::shared_ptr<ConsumerRecorder>& recorder() const noexcept { return recorder_; }
    bool IsReady() const { return health_->IsReady(); }
    bool BlockUntilReady(Millis timeout) const { return health_->WaitReady(timeout); }
    // The sync mode stays Idle: consumer mode never synchronizes.
    Status status() const { return health_->status(); }

    void Start();
    // Writes pending counts and unique keys, retrying for at most flush_timeout, then stops.
    // Called from the ready callback, which runs on the worker thread, it only requests the stop: the
    // thread writes what is pending and ends by itself once the callback returns, and the next `stop`
    // from another thread, or the destructor, joins it. The consumer must not be destroyed from its
    // own callback.
    void stop();

private:
    void Run();

    RuntimeConfig config_;
    std::shared_ptr<ConsumerStorage> storage_;
    std::shared_ptr<ConsumerRecorder> recorder_;
    std::shared_ptr<Health> health_;
    // Monotonic, so the ready time cannot go negative when the wall clock is stepped back.
    std::chrono::steady_clock::time_point created_at_;
    StopSignal stop_;
    std::mutex mutex_;
    std::condition_variable flush_early_;
    bool flush_requested_ = false;
    ReadyCallback ready_callback_;
    bool started_ = false;
    bool stopped_ = false;
    std::thread thread_;
    // Set by the worker thread when it starts; lets `stop` recognise a call made from that thread.
    std::atomic<std::thread::id> worker_id_{};
};

}  // namespace split::runtime

#endif
