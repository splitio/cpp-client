#include "runtime/recorder.hpp"

#include <algorithm>
#include <iterator>
#include <string>

#include "runtime/flavor.hpp"

namespace split::runtime {

namespace {

const std::string kImpressionsField = "impressionsQueueSize";
const std::string kEventsField = "eventsQueueSize";
const std::string kBytes = std::to_string(kMaxEventsBytes);

std::string Full(const std::string& field) {
    return "the " + field + " queue is full. Consider increasing `" + field + "` in the configuration";
}

template <typename T>
std::vector<T> Take(std::deque<T>& from, std::size_t n) {
    n = std::min(n, from.size());
    std::vector<T> out(std::make_move_iterator(from.begin()), std::make_move_iterator(from.begin() + n));
    from.erase(from.begin(), from.begin() + n);
    return out;
}

template <typename T>
std::size_t Requeue(std::deque<T>& failed, std::vector<T> batch, std::size_t cap) {
    const std::size_t room = std::min(cap > failed.size() ? cap - failed.size() : 0, batch.size());
    std::move(batch.begin(), batch.begin() + room, std::back_inserter(failed));
    return batch.size() - room;
}

}  // namespace

void FlushSignals::Notify(unsigned kinds) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        pending_ |= kinds;
    }
    changed_.notify_all();
}

unsigned FlushSignals::WaitUntil(std::chrono::steady_clock::time_point deadline) {
    std::unique_lock<std::mutex> lock(mutex_);
    changed_.wait_until(lock, deadline, [&] { return pending_ != 0; });
    const unsigned out = pending_;
    pending_ &= kStop;  // a stop request stays visible to later waits
    return out;
}

bool DropEpisode::Note(std::uint64_t dropped) {
    if (dropped == 0) return false;
    const bool first = !active_;
    active_ = true;
    dropped_ += dropped;
    return first;
}

std::optional<std::uint64_t> DropEpisode::Close(bool has_room) {
    if (!active_ || !has_room) return std::nullopt;
    active_ = false;
    return std::exchange(dropped_, 0);
}

Recorder::Recorder(const RuntimeConfig& config, std::shared_ptr<TelemetryStorage> telemetry)
    : consent_(config.consent),
      impressions_queue_size_(config.impressions_queue_size),
      events_queue_size_(config.events_queue_size),
      flavor_(config.flavor),
      restored_counts_limit_(flavor_->recording_limits().restored_counts_limit),
      bounds_failed_events_by_size_(flavor_->recording_limits().bounds_failed_events_by_size),
      telemetry_(std::move(telemetry)),
      logger_(config.logger.WithComponent("delivery")),
      manager_(config.impressions_mode, flavor_->recording_limits().observer_cache_size),
      unique_keys_(core::kUniqueKeysCacheSize) {}

void Recorder::Note(DropEpisode& episode, std::uint64_t dropped, bool has_room, const std::string& opened,
                    const std::string& closed_prefix, const std::string& closed_suffix) {
    std::lock_guard<std::mutex> lock(episodes_mutex_);
    // A drop opens the episode and cannot close it in the same call.
    if (episode.Note(dropped)) {
        logger_.Warning(opened);
        return;
    }
    if (auto total = episode.Close(has_room)) {
        logger_.Warning(closed_prefix + std::to_string(*total) + closed_suffix);
    }
}

std::vector<core::Impression> Recorder::RecordTreatment(Operation operation, std::int64_t latency_ms,
                                                        std::vector<core::DecoratedImpression> impressions) {
    telemetry_->RecordLatency(operation, latency_ms);
    impressions.erase(
        std::remove_if(impressions.begin(), impressions.end(),
                       [&](const core::DecoratedImpression& d) { return !flavor_->Serves(d.impression.key_name); }),
        impressions.end());
    if (impressions.empty()) return {};
    // Declined: nothing is queued or counted and the impression listener hears nothing either.
    if (consent_.load() == Consent::kDeclined) return {};
    std::vector<std::pair<core::Impression, bool>> pairs;
    pairs.reserve(impressions.size());
    for (auto& d : impressions) pairs.emplace_back(std::move(d.impression), d.disabled);
    std::pair<core::ProcessedImpressions, std::size_t> result;
    {
        std::lock_guard<std::mutex> lock(manager_mutex_);
        result = manager_.Process(std::move(pairs), NowMs());
    }
    auto& [processed, deduped] = result;
    if (deduped > 0) telemetry_->RecordCounter(Counter::kImpressionsDeduped, static_cast<std::int64_t>(deduped));
    // Consent can be declined while this runs. Each product is admitted under its own lock with consent read
    // again there; DiscardUserData takes the same locks after the decline is published, so whatever is admitted
    // before it is discarded and nothing is admitted after it.
    PutImpressions(std::move(processed.to_log));
    if (!processed.to_count.empty()) {
        std::lock_guard<std::mutex> lock(counter_mutex_);
        if (!Declined()) counter_.Track(processed.to_count, 1);
    }
    if (!processed.unique_keys.empty()) {
        bool is_full = false;
        {
            std::lock_guard<std::mutex> lock(unique_keys_mutex_);
            if (!Declined()) {
                for (const auto& [key, feature] : processed.unique_keys) unique_keys_.Track(key, feature);
                is_full = unique_keys_.IsFull();
            }
        }
        if (is_full) signals_.Notify(FlushSignals::kUniqueKeys);
    }
    // The impression listener hears nothing once consent is declined, as for a call made after the decline.
    if (Declined()) return {};
    return std::move(processed.for_listener);
}

void Recorder::PutImpressions(std::vector<core::Impression> impressions) {
    if (impressions.empty()) return;
    const std::size_t total = impressions.size();
    std::size_t stored = 0;
    bool is_full = false, has_room = false;
    {
        std::lock_guard<std::mutex> lock(impressions_mutex_);
        if (Declined()) return;  // not a drop: declined consent records nothing
        const std::size_t free =
            impressions_queue_size_ > impressions_.size() ? impressions_queue_size_ - impressions_.size() : 0;
        stored = std::min(free, total);
        std::move(impressions.begin(), impressions.begin() + stored, std::back_inserter(impressions_));
        is_full = impressions_.size() >= impressions_queue_size_;
        has_room = !is_full;
    }
    telemetry_->RecordCounter(Counter::kImpressionsQueued, static_cast<std::int64_t>(stored));
    if (is_full) signals_.Notify(FlushSignals::kImpressions);
    const std::uint64_t dropped = total - stored;
    if (dropped > 0) telemetry_->RecordCounter(Counter::kImpressionsDropped, static_cast<std::int64_t>(dropped));
    Note(impressions_episode_, dropped, has_room, Full(kImpressionsField),
         "the " + kImpressionsField + " queue has room again; ", " were dropped while it was full");
}

Recorder::EventAdmission Recorder::AdmitEvent(core::Event&& event) {
    EventAdmission admission;
    const std::size_t size = event.size;
    std::lock_guard<std::mutex> lock(events_mutex_);
    if (Declined()) {
        admission.declined = true;
        return admission;
    }
    // An event is dropped for size when it would reach the byte limit, including one that
    // is exactly kMaxEventsBytes on its own.
    admission.over_bytes = size >= kMaxEventsBytes || events_bytes_ + size >= kMaxEventsBytes;
    admission.accepted = events_.size() < events_queue_size_ && !admission.over_bytes;
    if (admission.accepted) {
        events_bytes_ += size;
        events_.push_back(std::move(event));
    }
    admission.is_full = events_.size() >= events_queue_size_;
    admission.has_room = events_.size() < events_queue_size_ && events_bytes_ + 1 < kMaxEventsBytes;
    return admission;
}

bool Recorder::RecordEvent(core::Event event, std::int64_t latency_ms) {
    telemetry_->RecordLatency(Operation::TrackCall(), latency_ms);
    if (!flavor_->Serves(event.key)) return false;
    if (consent_.load() == Consent::kDeclined) return false;
    const EventAdmission admitted = AdmitEvent(std::move(event));
    if (admitted.declined) return false;
    const bool accepted = admitted.accepted;
    if (admitted.is_full || !accepted) signals_.Notify(FlushSignals::kEvents);
    telemetry_->RecordCounter(accepted ? Counter::kEventsQueued : Counter::kEventsDropped, 1);
    // A byte-limit drop is its own episode: naming eventsQueueSize would point at the wrong knob.
    const std::uint64_t count_drop = !accepted && !admitted.over_bytes ? 1 : 0;
    const std::uint64_t byte_drop = !accepted && admitted.over_bytes ? 1 : 0;
    Note(events_episode_, count_drop, admitted.has_room && accepted, Full(kEventsField),
         "the " + kEventsField + " queue has room again; ", " were dropped while it was full");
    Note(events_bytes_episode_, byte_drop, admitted.has_room && accepted,
         "the events queue reached its " + kBytes + " byte limit. This is not eventsQueueSize",
         "the events queue is under its " + kBytes + " byte limit again; ", " were dropped while it was over");
    return accepted;
}

void Recorder::DiscardUserData() {
    {
        std::lock_guard<std::mutex> lock(impressions_mutex_);
        impressions_.clear();
        failed_impressions_.clear();
    }
    {
        std::lock_guard<std::mutex> lock(events_mutex_);
        events_.clear();
        events_bytes_ = 0;
        failed_events_.clear();
        failed_events_bytes_ = 0;
    }
    {
        std::lock_guard<std::mutex> lock(counter_mutex_);
        counter_.PopAll();
    }
    {
        std::lock_guard<std::mutex> lock(unique_keys_mutex_);
        unique_keys_.PopAll();
        // The pairs just discarded must not be remembered as seen: after a later grant the same pair is new data
        // and is reported. The impressions observer keeps its memory, as it does in the JS and Dart SDKs.
        unique_keys_.ClearFilter();
    }
}

void Recorder::set_consent(Consent consent) {
    const Consent before = consent_.exchange(consent);
    if (before == consent) return;
    if (consent == Consent::kDeclined) {
        DiscardUserData();
    } else if (consent == Consent::kGranted) {
        signals_.Notify(FlushSignals::kImpressions | FlushSignals::kEvents | FlushSignals::kUniqueKeys);
    }
}

std::size_t Recorder::QueuedImpressions() const {
    std::lock_guard<std::mutex> lock(impressions_mutex_);
    return impressions_.size();
}

std::size_t Recorder::QueuedEvents() const {
    std::lock_guard<std::mutex> lock(events_mutex_);
    return events_.size();
}

std::pair<std::size_t, std::size_t> Recorder::Pending() const {
    std::size_t impressions = 0, events = 0;
    {
        std::lock_guard<std::mutex> lock(impressions_mutex_);
        impressions = impressions_.size() + failed_impressions_.size();
    }
    {
        std::lock_guard<std::mutex> lock(events_mutex_);
        events = events_.size() + failed_events_.size();
    }
    return {impressions, events};
}

std::vector<core::Impression> Recorder::PopImpressions(std::size_t count) {
    std::vector<core::Impression> taken;
    bool has_room = false;
    {
        std::lock_guard<std::mutex> lock(impressions_mutex_);
        taken = Take(impressions_, count);
        has_room = impressions_.size() < impressions_queue_size_;
    }
    // A pop is what ends an episode.
    Note(impressions_episode_, 0, has_room, "", "the " + kImpressionsField + " queue has room again; ",
         " were dropped while it was full");
    return taken;
}

std::vector<core::Event> Recorder::PopEvents(std::size_t count) {
    std::vector<core::Event> taken;
    bool has_room = false;
    {
        std::lock_guard<std::mutex> lock(events_mutex_);
        taken = Take(events_, count);
        for (const auto& e : taken) events_bytes_ -= std::min(events_bytes_, e.size);
        has_room = events_.size() < events_queue_size_ && events_bytes_ < kMaxEventsBytes;
    }
    Note(events_episode_, 0, has_room, "", "the " + kEventsField + " queue has room again; ",
         " were dropped while it was full");
    Note(events_bytes_episode_, 0, has_room, "", "the events queue is under its " + kBytes + " byte limit again; ",
         " were dropped while it was over");
    return taken;
}

std::vector<core::CountPerFeature> Recorder::PopCounts() {
    std::lock_guard<std::mutex> lock(counter_mutex_);
    return counter_.PopAll();
}

core::UniqueKeysTracker::Keys Recorder::PopUniqueKeys() {
    std::lock_guard<std::mutex> lock(unique_keys_mutex_);
    return unique_keys_.PopAll().first;
}

void Recorder::RestoreCounts(const std::vector<core::CountPerFeature>& counts) {
    std::size_t dropped = 0;
    {
        std::lock_guard<std::mutex> lock(counter_mutex_);
        if (Declined()) return;
        dropped = counter_.Restore(counts, restored_counts_limit_);
    }
    if (dropped > 0) logger_.Warning(std::to_string(dropped) + " impression counts were dropped after a failed post");
}

void Recorder::RestoreUniqueKeys(const core::Json& body) {
    std::size_t dropped = 0;
    {
        std::lock_guard<std::mutex> lock(unique_keys_mutex_);
        if (Declined()) return;
        dropped = flavor_->UniqueKeys().Restore(body, unique_keys_);
    }
    if (dropped > 0) logger_.Warning(std::to_string(dropped) + " unique keys were dropped after a failed post");
}

void Recorder::ClearUniqueKeysFilter() {
    std::lock_guard<std::mutex> lock(unique_keys_mutex_);
    unique_keys_.ClearFilter();
}

std::vector<core::Impression> Recorder::TakeImpressions(std::size_t bulk, bool retry_only, bool* from_retry) {
    std::vector<core::Impression> batch;
    {
        std::lock_guard<std::mutex> lock(impressions_mutex_);
        batch = Take(failed_impressions_, bulk);
    }
    if (from_retry) *from_retry = !batch.empty();
    if (retry_only && !batch.empty()) return batch;
    if (batch.size() < bulk) {
        auto more = PopImpressions(bulk - batch.size());
        std::move(more.begin(), more.end(), std::back_inserter(batch));
    }
    return batch;
}

std::vector<core::Event> Recorder::TakeEvents(std::size_t bulk, bool retry_only, bool* from_retry) {
    std::vector<core::Event> batch;
    {
        std::lock_guard<std::mutex> lock(events_mutex_);
        batch = Take(failed_events_, bulk);
        for (const auto& e : batch) failed_events_bytes_ -= std::min(failed_events_bytes_, e.size);
    }
    if (from_retry) *from_retry = !batch.empty();
    if (retry_only && !batch.empty()) return batch;
    if (batch.size() < bulk) {
        auto more = PopEvents(bulk - batch.size());
        std::move(more.begin(), more.end(), std::back_inserter(batch));
    }
    return batch;
}

std::size_t Recorder::RequeueImpressions(std::vector<core::Impression> batch) {
    std::lock_guard<std::mutex> lock(impressions_mutex_);
    // A batch in flight when consent was declined is discarded with the rest, not kept for a retry.
    if (Declined()) return 0;
    return Requeue(failed_impressions_, std::move(batch), impressions_queue_size_);
}

std::size_t Recorder::RequeueEvents(std::vector<core::Event> batch) {
    std::lock_guard<std::mutex> lock(events_mutex_);
    if (Declined()) return 0;
    if (!bounds_failed_events_by_size_) {
        const std::size_t before = failed_events_.size();
        const std::size_t dropped = Requeue(failed_events_, std::move(batch), events_queue_size_);
        for (std::size_t i = before; i < failed_events_.size(); ++i) failed_events_bytes_ += failed_events_[i].size;
        return dropped;
    }
    std::size_t kept = 0;
    for (auto& e : batch) {
        if (failed_events_.size() >= events_queue_size_ || failed_events_bytes_ + e.size >= kMaxEventsBytes) break;
        failed_events_bytes_ += e.size;
        failed_events_.push_back(std::move(e));
        ++kept;
    }
    return batch.size() - kept;
}

}  // namespace split::runtime
