#ifndef SPLIT_RUNTIME_RECORDER_HPP_
#define SPLIT_RUNTIME_RECORDER_HPP_

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/client.hpp"
#include "core/impressions.hpp"
#include "runtime/config.hpp"
#include "runtime/telemetry.hpp"

namespace split::runtime {

// Impression and event recording, ported from `recorder.rs` (Python `recorder/recorder.py` and
// the in-memory impression and event storages). Recording takes short locks only: queues are
// bounded, a full queue asks the delivery thread for an early flush and drops what does not
// fit, counting it in telemetry. Evaluation never waits on the network.

// Events queue byte limit (`MAX_SIZE_BYTES`).
inline constexpr std::size_t kMaxEventsBytes = 5 * 1024 * 1024;

// Early-flush requests from the recording threads to the delivery thread.
class FlushSignals {
public:
    enum Kind : unsigned { kImpressions = 1, kEvents = 2, kUniqueKeys = 4, kConfig = 8, kStop = 16 };
    void Notify(unsigned kinds);
    // Waits until a request arrives or `deadline` passes; returns and clears the requests.
    unsigned WaitUntil(std::chrono::steady_clock::time_point deadline);

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    unsigned pending_ = 0;
};

// Drops since the queue last had room: one warning when the episode opens, one summary with
// the total when the queue has room again.
class DropEpisode {
public:
    // Returns true when this drop opens the episode.
    bool Note(std::uint64_t dropped);
    // Closes the episode when the queue has room. Returns the total dropped.
    std::optional<std::uint64_t> Close(bool has_room);

private:
    bool active_ = false;
    std::uint64_t dropped_ = 0;
};

class Recorder {
public:
    Recorder(const RuntimeConfig& config, std::shared_ptr<TelemetryStorage> telemetry);

    TelemetryStorage& telemetry() noexcept { return *telemetry_; }
    FlushSignals& signals() noexcept { return signals_; }
    // Consent for impressions and events. Declined records nothing and discards what is queued;
    // Unknown queues without delivering; moving to Granted asks the delivery thread to send.
    Consent consent() const noexcept { return consent_.load(); }
    void set_consent(Consent consent);
    // Drops every queued impression, event, count and unique key.
    void DiscardUserData();

    // `record_treatment_stats`: records the latency, runs the impressions strategy, queues what
    // must be sent and feeds the counter and unique-keys tracker. Returns the impressions the
    // impression listener should receive.
    std::vector<core::Impression> RecordTreatment(Operation operation, std::int64_t latency_ms,
                                                  std::vector<core::DecoratedImpression> impressions);

    // `record_track_stats`: false when the event was dropped because the queue is full or would
    // reach kMaxEventsBytes.
    bool RecordEvent(core::Event event, std::int64_t latency_ms);

    std::size_t QueuedImpressions() const;
    std::size_t QueuedEvents() const;
    // Impressions and events not yet delivered, including failed bulks waiting for a retry.
    std::pair<std::size_t, std::size_t> Pending() const;

    std::vector<core::Impression> PopImpressions(std::size_t count);
    std::vector<core::Event> PopEvents(std::size_t count);
    std::vector<core::CountPerFeature> PopCounts();
    core::UniqueKeysTracker::Keys PopUniqueKeys();
    void RestoreCounts(const std::vector<core::CountPerFeature>& counts);
    // Accepts the server `{f, ks}` body, or the client-side `{k, fs}` body in device mode.
    void RestoreUniqueKeys(const core::Json& body);
    void ClearUniqueKeysFilter();

    // Failed bulks first, then the queue, up to `bulk` items. With `retry_only`, only the failed ones: a
    // retry of them does not carry new data that has never been tried. When there are no failed ones (consent
    // was declined and discarded them, say), the batch is fresh data. `from_retry`, when given, tells which.
    std::vector<core::Impression> TakeImpressions(std::size_t bulk, bool retry_only = false,
                                                  bool* from_retry = nullptr);
    std::vector<core::Event> TakeEvents(std::size_t bulk, bool retry_only = false, bool* from_retry = nullptr);
    // Keeps a failed batch for the next attempt, bounded by the queue size. Returns the drops.
    std::size_t RequeueImpressions(std::vector<core::Impression> batch);
    std::size_t RequeueEvents(std::vector<core::Event> batch);

private:
    void PutImpressions(std::vector<core::Impression> impressions);
    void Note(DropEpisode& episode, std::uint64_t dropped, bool has_room, const std::string& opened,
              const std::string& closed_prefix, const std::string& closed_suffix);

    // How the events queue took an event.
    struct EventAdmission {
        bool accepted = false;
        bool is_full = false;
        bool has_room = false;
        bool over_bytes = false;
        bool declined = false;  // consent was declined: not queued, and not a drop
    };
    // Read under the lock of the queue being written, so a recording that races a decline either lands before
    // DiscardUserData clears that queue or sees the decline (set_consent publishes it before discarding).
    bool Declined() const noexcept { return consent_.load() == Consent::kDeclined; }
    // Queues the event if it fits, and says how full the queue is afterwards.
    EventAdmission AdmitEvent(core::Event&& event);

    std::atomic<Consent> consent_{Consent::kGranted};
    std::size_t impressions_queue_size_;
    std::size_t events_queue_size_;
    // Decides which keys are recorded; its `RecordingLimits` say how much is kept.
    std::shared_ptr<const Flavor> flavor_;
    std::size_t restored_counts_limit_;
    bool bounds_failed_events_by_size_;
    std::shared_ptr<TelemetryStorage> telemetry_;
    Logger logger_;
    FlushSignals signals_;

    std::mutex manager_mutex_;
    core::ImpressionsManager manager_;
    mutable std::mutex impressions_mutex_;
    std::deque<core::Impression> impressions_;
    std::deque<core::Impression> failed_impressions_;
    mutable std::mutex events_mutex_;
    std::deque<core::Event> events_;
    std::size_t events_bytes_ = 0;
    std::deque<core::Event> failed_events_;
    std::size_t failed_events_bytes_ = 0;
    std::mutex counter_mutex_;
    core::Counter counter_;
    std::mutex unique_keys_mutex_;
    core::UniqueKeysTracker unique_keys_;
    std::mutex episodes_mutex_;
    DropEpisode impressions_episode_;
    DropEpisode events_episode_;
    DropEpisode events_bytes_episode_;
};

}  // namespace split::runtime

#endif
