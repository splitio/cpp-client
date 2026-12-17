#ifndef SPLIT_RUNTIME_RUNTIME_HPP_
#define SPLIT_RUNTIME_RUNTIME_HPP_

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

#include "core/model.hpp"
#include "runtime/config.hpp"
#include "runtime/recorder.hpp"
#include "runtime/snapshot_cache.hpp"
#include "runtime/status.hpp"
#include "runtime/storage.hpp"
#include "runtime/sync.hpp"
#include "runtime/telemetry.hpp"

namespace split::runtime {

class DataSync;

// Owns storage, health, the recorder and the background threads, ported from `runtime.rs`.
// Evaluation reads `snapshot()`; recording goes through `recorder()`. Two threads run after
// `Start()`: one syncs definitions (initial sync, then streaming or polling), one delivers
// recorded data. `Stop()` ends both and flushes the queues first, for at most `flush_timeout`.
// The SDK becomes ready on the first complete successful sync. A retryable initial failure keeps
// it not ready while streaming or polling continue and retry the full sync; HTTP 414 stops
// synchronization with an error.
class Runtime {
public:
    // Called once, after the first complete successful sync, on a sync thread.
    using ReadyCallback = std::function<void()>;

    Runtime(RuntimeConfig config, EventSink sink = {}, SyncTimings timings = {});
    ~Runtime();
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

    void OnReady(ReadyCallback callback);
    // Called once, from `start`, when the persisted cache was loaded. Set before start.
    void OnReadyFromCache(ReadyCallback callback);
    // True once the persisted cache was loaded; evaluation can then use its (possibly stale) data
    // before `IsReady`.
    bool ReadyFromCache() const noexcept { return from_cache_.load(); }
    // When the loaded cache was last written (ms since the epoch); nullopt when none was loaded.
    std::optional<std::int64_t> CacheSavedMs() const noexcept {
        const std::int64_t saved = cache_saved_ms_.load();
        return saved > 0 ? std::optional<std::int64_t>(saved) : std::nullopt;
    }
    // Called, on a sync thread, when the memberships of a key arrive from the service for the first
    // time (client-side SDKs). Set before start.
    void OnMembershipsLoaded(std::function<void(const std::string&)> callback);
    // Called, on a sync thread, with the key and the segment names when the memberships of a key changed
    // (client-side SDKs). Without it the change is reported through the event sink, without the key.
    // Set before start.
    void OnKeySegmentsUpdated(std::function<void(const std::string&, const NameSet&)> callback);
    // Also receives every streaming telemetry record. Set before start.
    void OnPushTelemetry(std::function<void(const PushTelemetry&)> sink);

    const std::shared_ptr<Recorder>& recorder() const noexcept { return recorder_; }
    const std::shared_ptr<TelemetryStorage>& telemetry() const noexcept { return telemetry_; }
    const std::shared_ptr<InMemoryStorage>& storage() const noexcept { return storage_; }
    const RuntimeConfig& config() const noexcept { return config_; }

    // Current definitions; never blocks on synchronization.
    std::shared_ptr<const Snapshot> snapshot() const { return storage_->snapshot(); }

    bool IsReady() const { return health_->IsReady(); }
    // Blocks until ready or `timeout` elapsed. Returns readiness.
    bool BlockUntilReady(Millis timeout) const { return health_->WaitReady(timeout); }
    Status status() const { return health_->status(); }
    bool IsRunning() const;

    // Starts the background threads. Idempotent; a stopped runtime does not restart. Throws
    // HttpError(Config) when the HTTP configuration cannot be used.
    void Start();

    // Client-side SDKs: starts serving another matching key. Its memberships are fetched in the
    // background and streaming reconnects to cover it. False when the key is already served, the
    // limit is reached, the runtime is not running, or this is not a client-side SDK.
    bool AddKey(const std::string& key);
    // Stops serving a key added with AddKey and forgets its memberships. False for the first key
    // and for a key not served.
    bool RemoveKey(const std::string& key);
    // Retires any client-side membership, including bootstrap after its last full client is destroyed.
    bool RetireKey(const std::string& key);

    // Sends the queued impressions, events, counts and unique keys now, for at most `timeout`.
    // Returns true when everything queued was delivered. Does nothing before start or after
    // stop. Safe to call from any thread.
    bool Flush(Millis timeout);

    // Stops the threads and waits for them. Queued impressions, events, counts, unique keys and
    // usage statistics are flushed first, for at most `flush_timeout`; what is left is logged.
    // Returns true when everything was delivered. Safe to call more than once.
    // Called from a ready callback, which runs on the sync thread that `stop` would have to join,
    // it only requests the stop and returns false; the thread ends once the callback returns, and the
    // join and the flush happen in the next `stop` from another thread or in the destructor. The
    // runtime must not be destroyed from its own callback.
    bool stop();

private:
    // Logs the outcome of the final flush in `stop`: `failures` names the kinds that raised an exception.
    void ReportFinalFlush(bool ok, const std::string& failures);
    void RunSync();
    void MarkReady();
    // Builds the sync and delivery machinery and loads the persisted cache, if any. Returns true when
    // the cache was loaded. The caller holds `mutex_`.
    bool Prepare();
    // Loads the persisted cache into storage. True when there was one. Called before the threads run.
    bool LoadCache();
    // Started, and neither stopped nor being stopped. The caller holds `mutex_`.
    bool Running() const noexcept { return started_ && !stopped_ && !stop_deferred_; }

    RuntimeConfig config_;
    EventSink sink_;
    SyncTimings timings_;
    // Monotonic: durations taken from the wall clock go negative when it is stepped back (NTP, VM sync).
    std::chrono::steady_clock::time_point created_at_;
    std::shared_ptr<InMemoryStorage> storage_;
    std::shared_ptr<Health> health_;
    std::shared_ptr<TelemetryStorage> telemetry_;
    std::shared_ptr<Recorder> recorder_;
    std::shared_ptr<StopSignal> stop_;
    // Aborts in-flight requests of the sync and delivery threads respectively.
    std::shared_ptr<std::atomic<bool>> abort_sync_;
    std::shared_ptr<std::atomic<bool>> abort_delivery_;

    mutable std::mutex mutex_;
    ReadyCallback ready_callback_;
    ReadyCallback ready_from_cache_callback_;
    std::function<void(const std::string&)> memberships_loaded_callback_;
    std::function<void(const std::string&, const NameSet&)> key_segments_callback_;
    std::shared_ptr<SnapshotCache> cache_;
    std::atomic<bool> from_cache_{false};
    std::atomic<std::int64_t> cache_saved_ms_{0};
    std::function<void(const PushTelemetry&)> push_telemetry_;
    std::shared_ptr<SyncContext> sync_;
    std::shared_ptr<DataSync> data_;
    std::thread sync_thread_;
    std::thread delivery_thread_;
    bool started_ = false;
    bool stopped_ = false;
    // `stop` was called on the sync thread: the stop is requested, the join and the flush are left to a
    // later `stop` from another thread.
    bool stop_deferred_ = false;
    bool flushed_ = true;
    // Set by the sync thread when it starts; lets `stop` recognise a call made from that thread.
    std::atomic<std::thread::id> sync_thread_id_{};
};

}  // namespace split::runtime

#endif
