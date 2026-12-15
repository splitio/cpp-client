#ifndef SPLIT_RUNTIME_STATUS_HPP_
#define SPLIT_RUNTIME_STATUS_HPP_

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

namespace split::runtime {

// Readiness and the read-only health API, ported from `status.rs`.

enum class Resource { kFlags, kSegments };

enum class SyncMode {
    // Not started, stopped, or `sync_enabled = false` after the initial sync.
    kIdle,
    kPolling,
    kStreaming,
};

struct Status {
    bool ready = false;
    SyncMode mode = SyncMode::kIdle;
    // Wall-clock ms of the last successful sync per resource.
    std::map<Resource, std::int64_t> last_successful_sync;
};

class Health {
public:
    void RecordSuccess(Resource resource);
    void SetMode(SyncMode mode);
    void SetReady();
    bool IsReady() const;
    // Blocks until ready, closed or `timeout` elapses. Returns readiness.
    bool WaitReady(std::chrono::milliseconds timeout) const;
    // Wakes the WaitReady callers (now and later) without making the backend ready: it is shutting down.
    void Close();
    Status status() const;

private:
    mutable std::mutex mutex_;
    mutable std::condition_variable ready_changed_;
    Status state_;
    bool closed_ = false;
};

// A stop request that interruptible sleeps observe. Shared by the background threads.
class StopSignal {
public:
    // A signal that stops on its own request or when this one stops.
    std::shared_ptr<StopSignal> Child();
    void RequestStop();
    bool StopRequested() const;
    // Sleeps for `duration` unless a stop is requested first. Returns true when stopped.
    bool WaitFor(std::chrono::milliseconds duration) const;

private:
    mutable std::mutex mutex_;
    mutable std::condition_variable changed_;
    bool stopped_ = false;
    std::vector<std::weak_ptr<StopSignal>> children_;
};

}  // namespace split::runtime

#endif
