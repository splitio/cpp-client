#ifndef SPLIT_RUNTIME_SYNC_HPP_
#define SPLIT_RUNTIME_SYNC_HPP_

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>

#include "core/model.hpp"
#include "runtime/api.hpp"
#include "runtime/segment_feed.hpp"
#include "runtime/snapshot_cache.hpp"
#include "runtime/status.hpp"
#include "runtime/storage.hpp"

namespace split::runtime {

// Flag and segment synchronization, ported from `sync.rs` (Python `sync/split.py`,
// `sync/segment.py`, `sync/synchronizer.py`). Every call blocks the calling thread; waits end
// early when the stop signal fires.

// Exponential backoff (`util/backoff.py`): `min(base * 2^attempt, max)`.
class Backoff {
public:
    // With `jitter`, each wait is drawn uniformly from the upper half of the exponential wait.
    Backoff(Millis base, Millis max, bool jitter = false) : base_(base), max_(max), jitter_(jitter) {}
    Millis NextWait();
    void Reset() noexcept { attempt_ = 0; }

private:
    Millis base_;
    Millis max_;
    bool jitter_;
    unsigned attempt_ = 0;
};

// Retry timings. Defaults match Python (on-demand fetches) and Go (initial sync).
struct SyncTimings {
    Millis on_demand_base{10'000};
    Millis flags_on_demand_max{60'000};
    Millis segments_on_demand_max{60'000};
    unsigned on_demand_retries = 10;
    Millis sync_all_base{2'000};
    Millis sync_all_max{600'000};
    bool sync_all_jitter = false;
    // Streaming reconnect backoff: 1 s up to 30 min.
    Millis push_backoff_base{1'000};
    Millis push_backoff_max{30 * 60'000};
    // A streaming connection with no bytes for this long is restarted.
    Millis sse_idle_timeout{70'000};
    // The token is refreshed this long before it expires.
    Millis token_refresh_grace{10 * 60'000};
    // The token is never refreshed sooner than this after its connection started, however short its
    // lifetime, so a short-lived token cannot spin against the auth endpoint.
    Millis token_refresh_min{5'000};
};

// What the sync tells the SDK events manager. `names` lists the changed flags or segment.
enum class InternalEvent { kFlagsUpdated, kRuleBasedSegmentsUpdated, kSegmentsUpdated };
using EventSink = std::function<void(InternalEvent, const NameSet& names)>;

class SyncError : public std::runtime_error {
public:
    // HTTP 414: too many flag sets. Not retried. A client error is a 4xx other than 408 and 429 (Dart
    // `HttpStatusAction.doNotRetry`): repeating the request cannot fix it, so the initial sync does not.
    enum class Kind { kUriTooLong, kClientError, kApi };
    SyncError(Kind kind, const std::string& message) : std::runtime_error(message), kind_(kind) {}
    Kind kind() const noexcept { return kind_; }

private:
    Kind kind_;
};

// What asked for a flag fetch. Only a fetch started by a streaming notification (and its CDN-bypass
// retry) sends `Cache-Control: no-cache`: the initial sync, periodic polls and the catch-up after
// streaming comes up do not (Dart `FlagsFetcher.fetchWithOptions`).
enum class FetchTrigger { kPoll, kStreaming };

// Maximum concurrent segment fetches (`sync/segment.py` `_MAX_WORKERS`).
inline constexpr std::size_t kMaxSegmentWorkers = 10;

// Outcome of `SyncContext::SyncAll`. `UriTooLong` (HTTP 414) is a configuration error: the flag
// sets filter makes the request too long, and retrying cannot fix it. A failed sync that hit a client
// error is `kFailed` without retries; polling picks it up on its next period.
enum class SyncAllResult { kSynced, kFailed, kUriTooLong };

class SyncContext {
public:
    SyncContext(std::shared_ptr<InMemoryStorage> storage, std::shared_ptr<SplitsApi> splits, EventSink sink,
                std::shared_ptr<Health> health, SyncTimings timings, core::ParseOptions parse_options, Logger logger,
                std::shared_ptr<StopSignal> stop);

    // The part of synchronization that differs between the server-side and client-side SDKs: how
    // segment membership is kept current. Set before any synchronization starts.
    void set_segment_feed(std::unique_ptr<SegmentFeed> feed) { segment_feed_ = std::move(feed); }
    SegmentFeed& segment_feed() noexcept { return *segment_feed_; }

    // Syncs flags, bypassing the CDN when `till` is not reached (`SynchronizeSplits` of the
    // split synchronizer). Returns the standard segments the fetched definitions reference.
    // Throws SyncError.
    NameSet SynchronizeFlags(std::optional<std::int64_t> till, std::optional<std::int64_t> rbs_till,
                             FetchTrigger trigger = FetchTrigger::kPoll);

    // Syncs flags, then the segments not yet stored when `sync_segments` (`Synchronizer.
    // SynchronizeSplits`). The Rust SDK schedules those segments without waiting; here they
    // run before returning. Throws SyncError.
    void SynchronizeSplits(std::optional<std::int64_t> till, std::optional<std::int64_t> rbs_till, bool sync_segments,
                           FetchTrigger trigger = FetchTrigger::kPoll);

    // Initial synchronization (`Synchronizer.sync_all`): retries flags with backoff until they
    // sync, unless `retry` is false, the error is 414, or a stop is requested. Whether a segment
    // failure is retried too is up to the segment feed. The first success calls the `on_synced`
    // callback.
    SyncAllResult SyncAll(bool retry);

    // Mirrors every applied flag page into the persistent cache and saves it, and every memberships
    // update when the feed keeps them. Set before any synchronization starts.
    void set_cache(std::shared_ptr<SnapshotCache> cache) { cache_ = std::move(cache); }
    const std::shared_ptr<SnapshotCache>& cache() const noexcept { return cache_; }

    // Called once, by the first successful `SyncAll`, on the thread that ran it. Set before
    // any synchronization starts.
    void OnSynced(std::function<void()> callback) { on_synced_ = std::move(callback); }
    // True once a `SyncAll` succeeded.
    bool synced() const noexcept { return synced_.load(); }

    // Runs `apply` under the lock that keeps a flag fetch and its application together, so an
    // instant update cannot interleave with a fetch or a proxy spec reset.
    template <typename F>
    auto WithFlagLock(F&& apply) {
        FlagLock lock(*this);
        return apply();
    }

    // SPLIT_KILL's local kill (`InMemoryStorage::KillLocally`) without waiting for a fetch: applied
    // now when the flag lock is free, otherwise by the lock holder after its write and before it
    // releases the lock, so an in-flight fetch or proxy spec reset cannot undo it. Emits
    // FlagsUpdated when the kill is applied.
    void KillLocally(const std::string& name, const std::string& default_treatment, std::int64_t change_number);

    // Periodic flag and segment fetching until a stop is requested. Each runs first after one
    // period; a slow run delays the next one. Until a `SyncAll` succeeded, each flag period runs
    // a full `SyncAll` without retries instead.
    void Poll(Millis flags_every, Millis segments_every);
    // Same, until `stop` or the context's own stop signal fires.
    void Poll(Millis flags_every, Millis segments_every, StopSignal& stop);

    const SyncTimings& timings() const noexcept { return timings_; }
    // Parse one definition. A failure is logged at ERROR with its reason and `consequence`, which says what the
    // caller does with it; a definition without a name is always just skipped.
    std::optional<core::Flag> ParseFlag(const core::Json& raw, const char* consequence = "it is skipped") const;
    std::optional<core::RuleBasedSegment> ParseRbs(const core::Json& raw,
                                                   const char* consequence = "it is skipped") const;
    void Emit(InternalEvent event, const NameSet& names) const;
    // The segments a client-side key now belongs to or no longer belongs to changed. Goes to the key sink
    // when there is one, so a listener can tell the keys apart; to the event sink otherwise.
    void EmitKeySegments(const std::string& key, const NameSet& names) const;
    // Set before synchronization starts.
    void set_key_sink(std::function<void(const std::string&, const NameSet&)> sink) { key_sink_ = std::move(sink); }

    InMemoryStorage& storage() noexcept { return *storage_; }
    Health& health() noexcept { return *health_; }
    StopSignal& stop() noexcept { return *stop_; }
    const Logger& logger() const noexcept { return logger_; }

private:
    // One flag poll of `Poll`: logs a failure as an ERROR unless `stop` (or Destroy) cut it short.
    void PollFlagsOnce(const StopSignal& stop);

    // Holds `flag_fetch_mutex_`. Releasing it applies the pending local kills first.
    class FlagLock {
    public:
        explicit FlagLock(SyncContext& ctx) : ctx_(ctx), lock_(ctx.flag_fetch_mutex_) {}
        FlagLock(SyncContext& ctx, std::try_to_lock_t) : ctx_(ctx), lock_(ctx.flag_fetch_mutex_, std::try_to_lock) {}
        ~FlagLock() { Release(); }
        FlagLock(const FlagLock&) = delete;
        FlagLock& operator=(const FlagLock&) = delete;
        bool Owns() const noexcept { return lock_.owns_lock(); }
        void Release() {
            if (lock_.owns_lock()) ctx_.ReleaseFlagLock(lock_);
        }

    private:
        SyncContext& ctx_;
        std::unique_lock<std::mutex> lock_;
    };

    struct PendingKill {
        std::int64_t change_number = 0;
        std::string default_treatment;
    };

    // Applies the pending kills and unlocks, again while kills arrive and the lock is free.
    void ReleaseFlagLock(std::unique_lock<std::mutex>& lock);

    struct FlagSyncAttempt {
        bool ok = false;
        unsigned remaining = 0;
        std::int64_t change_number = -1;
        NameSet segments;
    };

    FetchOptions FlagOptions(std::optional<std::int64_t> till, FetchTrigger trigger) const;
    // Returns (flag change number, rbs change number, referenced segments).
    // One page of flag definitions. Throws SyncError.
    FlagsFetch FetchPage(std::int64_t cn, std::int64_t rbs_cn, const FetchOptions& options);
    // Logs one applied page of flag and rule-based segment changes and emits the update events. Runs without the fetch
    // lock.
    void ReportFlagUpdates(const SplitChanges& changes, bool storage_replaced, const NameSet& changed,
                           bool rbs_changed);
    std::tuple<std::int64_t, std::int64_t, NameSet> FetchFlagsUntil(const FetchOptions& options,
                                                                    std::optional<std::int64_t> till,
                                                                    std::optional<std::int64_t> rbs_till);
    FlagSyncAttempt AttemptFlagSync(const FetchOptions& options, std::optional<std::int64_t> till,
                                    std::optional<std::int64_t> rbs_till);
    std::shared_ptr<InMemoryStorage> storage_;
    std::shared_ptr<SplitsApi> splits_;
    EventSink sink_;
    std::function<void(const std::string&, const NameSet&)> key_sink_;
    std::shared_ptr<Health> health_;
    SyncTimings timings_;
    core::ParseOptions parse_options_;
    Logger logger_;
    std::shared_ptr<StopSignal> stop_;
    std::unique_ptr<SegmentFeed> segment_feed_;
    std::shared_ptr<SnapshotCache> cache_;
    std::function<void()> on_synced_;
    std::atomic<bool> synced_{false};
    // Keep a fetch and its application together, including proxy spec resets.
    std::mutex flag_fetch_mutex_;
    // Local kills waiting for the flag lock; the newest per flag.
    std::mutex pending_kills_mutex_;
    std::unordered_map<std::string, PendingKill> pending_kills_;
};

}  // namespace split::runtime

#endif
