#ifndef SPLIT_RUNTIME_DELIVERY_HPP_
#define SPLIT_RUNTIME_DELIVERY_HPP_

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "runtime/recorder.hpp"
#include "runtime/senders.hpp"
#include "runtime/status.hpp"
#include "runtime/storage.hpp"

namespace split::runtime {

// Periodic delivery of recorded data, ported from `DataSync` in `recorder.rs` (Python
// `ImpressionSynchronizer`, `EventSynchronizer`, `ImpressionsCountSynchronizer`,
// `UniqueKeysSynchronizer`, `ClearFilterSynchronizer`, `TelemetrySynchronizer`). All tasks run
// on one delivery thread, in turn.

// Counts a flush took and has not delivered, reported when `flush_timeout` cuts it short.
struct Unsent {
    std::size_t impressions = 0;
    std::size_t events = 0;
    std::size_t counts = 0;
    std::size_t unique_keys = 0;
    bool init_config = false;
};

// The server answered with a client error (a 4xx other than 408 and 429: 400, 404, 405, 413, 422, ...):
// resending the same request will not succeed and would block newer data, so the batch is dropped (Dart
// `HttpStatusAction.doNotRetry`). Other failures (408, 429, 5xx, network) are retried. A refused key (401,
// 403) is not permanent: like a transient failure it is retried once on the next scheduled run, then dropped.
bool IsPermanent(const ApiError& e);

// Client-side `keys/cs` bodies, `{"keys":[{"k":key,"fs":[features]}]}`, at most `max_bulk_size`
// features per body. Keys and features are sorted.
std::vector<core::Json> UniqueKeysCsBulks(const core::UniqueKeysTracker::Keys& cache, std::size_t max_bulk_size);

class DataSync {
public:
    DataSync(std::shared_ptr<Recorder> recorder, Senders senders, std::shared_ptr<InMemoryStorage> storage,
             RuntimeConfig config, std::chrono::steady_clock::time_point started_at);

    // Sends one bulk of impressions. The number handled (sent, or dropped because the server
    // rejected them permanently), or nullopt when the post failed and the bulk was kept.
    //
    // A failed bulk is kept and retried once, on the next scheduled run (`periodic`, which retries just
    // those items); when that fails too it is dropped, with a warning. Until then the full-queue signal
    // does not run the task again. Flushes (`periodic` false) keep what fails queued.
    std::optional<std::size_t> SyncImpressions(bool periodic = false);
    std::optional<std::size_t> SyncEvents(bool periodic = false);
    // Counts or keys whose post failed are put back for the next run. False on failure.
    bool SyncCounts();
    bool SyncUniqueKeys();
    // Also writes the periodic status line (INFO): `status_source` (set before RunPeriodic starts) gives the
    // synchronization half, this class adds what is stored and what is queued.
    void SyncStats();
    void SetStatusSource(std::function<std::string()> status_source) { status_source_ = std::move(status_source); }

    // Marks the init-config post as due; the delivery thread sends it on its next turn.
    void StartConfig();

    // Runs every periodic task until a stop is requested. Full queues trigger an early flush.
    void RunPeriodic(const StopSignal& stop);

    // Flush on stop: impressions, events, counts, unique keys, then the init config if still
    // due, each retried with backoff (100 ms up to 1 s) until `deadline`. A 401 or 403 stops the
    // retries of that flush: the key is refused, so another attempt within the same few seconds
    // cannot succeed. The data stays queued (this flush does not drop failed bulks). Usage statistics go
    // last so they include the drops counted during the flush. Returns true when everything was
    // delivered. A kind that throws fails alone; its error, named by the kind ("events: ..."), goes to `failures`
    // (joined with "; ") so the caller reports it once and does not take it for the deadline. Without
    // `failures`, each one is logged here.
    bool FlushAll(std::chrono::steady_clock::time_point deadline, std::string* failures = nullptr);

    // Sends everything queued now: impressions and events until their queues are empty, and
    // counts and unique keys, one attempt each. The four kinds are sent at the same time.
    // What fails stays queued; the periodic task retries it once, then drops it.
    // Usage statistics, the session length and the init config are not part of it. Returns true
    // when every kind was delivered (or consent keeps it queued). Safe to call while the
    // delivery thread runs: a batch that thread has in flight is waited for, so a true result
    // means everything queued before the call was delivered. `deadline` bounds the whole call:
    // a request still open at the deadline is cut off, and so is a wait for another thread's
    // post. What was cut off stays queued (the server may still have received it, so it can be
    // delivered twice).
    bool FlushNow(std::chrono::steady_clock::time_point deadline);

    Unsent unsent() const;

private:
    // Remembers that the service refused the SDK key (401 or 403), so FlushAll stops retrying.
    void NoteFailure(const ApiError& e);
    // Up to 3 attempts, 500 ms then 1 s apart. The error is logged only when all fail. With `stop`, a stop
    // request cuts the waits between attempts short and no further attempt is made.
    bool PostConfigWithRetry(std::chrono::steady_clock::time_point deadline, const StopSignal* stop = nullptr);
    // Sends bulks until the queue is empty. False when a post failed.
    template <typename F>
    static bool Drain(F&& sync);

    // One lock per kind of data, held from taking a batch off its queue until the post for it has
    // finished. Without it, a `FlushNow` that runs while the delivery thread holds the only batch
    // finds the queue empty and reports "delivered" while that batch is still in flight. With it,
    // the second caller waits for the first and then sees what is really left.
    std::timed_mutex impressions_send_mutex_;
    std::timed_mutex events_send_mutex_;
    std::timed_mutex counts_send_mutex_;
    std::timed_mutex unique_keys_send_mutex_;

    std::shared_ptr<Recorder> recorder_;
    Senders senders_;
    std::shared_ptr<InMemoryStorage> storage_;
    RuntimeConfig config_;
    std::chrono::steady_clock::time_point started_at_;
    mutable std::mutex mutex_;
    Unsent unsent_;
    bool config_due_ = false;
    bool config_sent_ = false;
    std::atomic<bool> key_refused_{false};
    std::function<std::string()> status_source_;
    // A failed bulk of that kind waits for its one retry on the next scheduled run.
    std::atomic<bool> impressions_retry_pending_{false};
    std::atomic<bool> events_retry_pending_{false};
};

}  // namespace split::runtime

#endif
