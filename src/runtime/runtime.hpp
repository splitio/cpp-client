#ifndef SPLIT_RUNTIME_RUNTIME_HPP_
#define SPLIT_RUNTIME_RUNTIME_HPP_

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

#include "core/model.hpp"
#include "runtime/cache.hpp"
#include "runtime/config.hpp"
#include "runtime/recorder.hpp"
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

    // Sends the queued impressions, events, counts and unique keys now, for at most `timeout`.
    // Returns true when everything queued was delivered. Does nothing before start or after
    // stop. Safe to call from any thread.
    bool Flush(Millis timeout);

    // Stops the threads and waits for them. Queued impressions, events, counts, unique keys and
    // usage statistics are flushed first, for at most `flush_timeout`; what is left is logged.
    // Returns true when everything was delivered. Safe to call more than once.
    bool stop();

private:
    void RunSync();
    void MarkReady();
    // Loads the persisted cache into storage. Called from `start` before the threads run.
    void LoadCache();

    RuntimeConfig config_;
    EventSink sink_;
    SyncTimings timings_;
    std::int64_t created_ms_;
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
    std::shared_ptr<DeviceCache> cache_;
    std::atomic<bool> from_cache_{false};
    std::function<void(const PushTelemetry&)> push_telemetry_;
    std::shared_ptr<SyncContext> sync_;
    std::shared_ptr<DataSync> data_;
    std::thread sync_thread_;
    std::thread delivery_thread_;
    bool started_ = false;
    bool stopped_ = false;
    bool flushed_ = true;
};

}  // namespace split::runtime

#endif
