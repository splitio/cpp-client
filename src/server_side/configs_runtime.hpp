#ifndef SPLIT_SERVER_SIDE_CONFIGS_RUNTIME_HPP_
#define SPLIT_SERVER_SIDE_CONFIGS_RUNTIME_HPP_

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/client.hpp"
#include "runtime/config.hpp"
#include "runtime/http.hpp"
#include "runtime/status.hpp"
#include "runtime/storage.hpp"
#include "server_side/configs_core.hpp"

namespace split::runtime {

// Harness Configs engine: downloads the configs, keeps them in memory and sends the impressions
// of their evaluations. Ported from the Python and Go Configs SDKs (beta).
//
// It authenticates with the SDK key, as those SDKs do for polling. There is no streaming and no
// segment download. Two background threads run until `stop`: one polls `GET /v1/configs`, one
// pushes `POST /testImpressions/bulk`.

struct ConfigsRuntimeOptions {
    // Base URLs of the configs and events services, e.g. `https://configs.split.io/api`.
    std::string configs_url;
    std::string events_url;
    Millis poll_interval{60'000};
    Millis impressions_interval{60'000};
    std::size_t impressions_bulk_size = 5000;
    std::size_t impressions_queue_size = 10000;
    // How long `stop` may spend sending what is still queued.
    Millis flush_timeout{5000};
};

class ConfigsRuntime {
public:
    // Starts both threads. `base` supplies the SDK key, timeouts, proxy, TLS, logger and header
    // hook; its service URLs are replaced by `options`. Throws HttpError(Config) for a URL or key
    // that cannot be used and std::system_error when a thread cannot start.
    ConfigsRuntime(RuntimeConfig base, ConfigsRuntimeOptions options);
    ~ConfigsRuntime();
    ConfigsRuntime(const ConfigsRuntime&) = delete;
    ConfigsRuntime& operator=(const ConfigsRuntime&) = delete;

    // The configs as of now. Never waits for a sync in progress.
    std::shared_ptr<const Snapshot> snapshot() const { return storage_.snapshot(); }

    bool IsReady() const { return health_.IsReady(); }
    // Blocks until the first sync succeeded or `timeout` elapses. Returns readiness.
    bool WaitReady(Millis timeout) const { return health_.WaitReady(timeout); }
    Status status() const { return health_.status(); }

    // Queues impressions for sending. Impressions beyond the queue size are dropped.
    void Record(std::vector<core::Impression> impressions);

    // Sends the queued impressions now, one attempt per batch, for at most `timeout`. Returns
    // true when nothing is left queued.
    bool Flush(Millis timeout);

    // Stops the threads and flushes. Idempotent.
    void stop();

    // Whether `stop` was called.
    bool IsStopped() const { return stopped_.load(); }

private:
    void SyncLoop();
    // One synchronization cycle: pages until the change number stops moving. Returns success.
    bool SyncOnce();
    void Apply(const core::configs::Changes& changes);
    void PushLoop();
    bool PushBatch();
    std::vector<core::Impression> TakeBatch();
    void Requeue(std::vector<core::Impression> batch);

    RuntimeConfig config_;
    ConfigsRuntimeOptions options_;
    HttpClient http_;
    Headers headers_;
    InMemoryStorage storage_;
    Health health_;
    std::shared_ptr<StopSignal> stop_;
    std::atomic<bool> stopped_{false};
    std::mutex queue_mutex_;
    std::deque<core::Impression> queue_;
    std::size_t dropped_ = 0;
    std::mutex send_mutex_;  // one batch in flight, so a flush and the push thread keep order
    std::thread sync_thread_;
    std::thread push_thread_;
};

}  // namespace split::runtime

#endif
