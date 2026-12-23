#include "runtime/delivery.hpp"
#include "runtime/flavor.hpp"
#include "runtime/thread_start.hpp"

#include <algorithm>
#include <array>
#include <exception>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace split::runtime {

namespace {

using Clock = std::chrono::steady_clock;

constexpr Millis kFlushRetryMin{100};
constexpr Millis kFlushRetryMax{1000};

// Runs one kind of the final flush. An exception fails that kind only and is kept in `error`, labelled with the kind:
// escaping a worker thread would end the process during Destroy. A kind that stopped because the SDK key was
// refused is labelled too, so the caller does not report it as a timeout.
bool SendCatching(const char* label, const std::function<bool()>& send, const std::atomic<bool>& key_refused,
                  std::string& error) {
    try {
        if (send()) return true;
        if (key_refused.load()) error = std::string(label) + ": the SDK key was refused (HTTP 401 or 403)";
        return false;
    } catch (const std::exception& e) {
        error = std::string(label) + ": " + e.what();
    } catch (...) {
        error = std::string(label) + ": unknown error";
    }
    return false;
}

// The non-empty entries of `errors`, separated by "; ".
template <std::size_t N>
std::string JoinErrors(const std::array<std::string, N>& errors) {
    std::string joined;
    for (const auto& error : errors) {
        if (!error.empty()) joined += (joined.empty() ? "" : "; ") + error;
    }
    return joined;
}

// Sleeps for `delay`, cut short at `deadline`. False when the deadline has passed.
bool SleepBefore(Clock::time_point deadline, Millis delay) {
    const auto now = Clock::now();
    if (now >= deadline) return false;
    std::this_thread::sleep_for(std::min<Clock::duration>(delay, deadline - now));
    return Clock::now() < deadline;
}

// Takes `mutex`. On a thread with a request deadline (a `Flush`), gives up when the deadline passes
// first, and the lock is then not owned; any other thread waits as long as it takes.
std::unique_lock<std::timed_mutex> LockSend(std::timed_mutex& mutex) {
    std::unique_lock<std::timed_mutex> lock(mutex, std::defer_lock);
    if (const auto deadline = CurrentRequestDeadline()) {
        static_cast<void>(lock.try_lock_for(*deadline - Clock::now()));  // the caller checks owns_lock()
    } else {
        lock.lock();
    }
    return lock;
}

// Runs every job on a thread of its own and waits for all of them. A job whose thread cannot be
// started runs on the calling thread instead.
void RunConcurrently(const std::vector<std::function<void()>>& jobs) {
    std::vector<std::thread> threads;
    std::vector<std::size_t> inline_jobs;
    for (std::size_t i = 0; i < jobs.size(); ++i) {
        try {
            threads.push_back(StartThread(jobs[i]));
        } catch (const std::system_error&) {
            inline_jobs.push_back(i);
        }
    }
    // The started threads are joined whatever an inline job does: a joinable std::thread must not be destroyed.
    std::exception_ptr failure;
    for (const std::size_t i : inline_jobs) {
        try {
            jobs[i]();
        } catch (...) {
            if (!failure) failure = std::current_exception();
        }
    }
    for (auto& t : threads) t.join();
    if (failure) std::rethrow_exception(failure);
}

}  // namespace

bool IsPermanent(const ApiError& e) {
    const auto s = e.status();
    // 401 and 403 are not dropped: the key may be accepted later. They are posted once per flush instead
    // (see `key_refused_`).
    return s && IsClientErrorStatus(*s) && *s != 401 && *s != 403;
}

std::vector<core::Json> UniqueKeysCsBulks(const core::UniqueKeysTracker::Keys& cache, std::size_t max_bulk_size) {
    max_bulk_size = std::max<std::size_t>(max_bulk_size, 1);
    std::map<std::string, std::set<std::string>> by_key;
    for (const auto& [feature, keys] : cache) {
        for (const auto& key : keys) by_key[key].insert(feature);
    }
    std::vector<core::Json> out;
    core::Json keys = core::Json::array();
    std::size_t in_bulk = 0;
    for (const auto& [key, features] : by_key) {
        core::Json fs = core::Json::array();
        for (const auto& feature : features) {
            if (in_bulk == max_bulk_size) {
                if (!fs.empty()) keys.push_back({{"k", key}, {"fs", std::move(fs)}});
                out.push_back({{"keys", std::move(keys)}});
                keys = core::Json::array();
                fs = core::Json::array();
                in_bulk = 0;
            }
            fs.push_back(feature);
            ++in_bulk;
        }
        if (!fs.empty()) keys.push_back({{"k", key}, {"fs", std::move(fs)}});
    }
    if (!keys.empty()) out.push_back({{"keys", std::move(keys)}});
    return out;
}

DataSync::DataSync(std::shared_ptr<Recorder> recorder, Senders senders, std::shared_ptr<InMemoryStorage> storage,
                   RuntimeConfig config, std::chrono::steady_clock::time_point started_at)
    : recorder_(std::move(recorder)),
      senders_(std::move(senders)),
      storage_(std::move(storage)),
      config_(std::move(config)),
      started_at_(started_at) {
    config_.logger = config_.logger.WithComponent("delivery");
    config_.NormalizeRates();
}

void DataSync::NoteFailure(const ApiError& e) {
    const auto status = e.status();
    if (status && (*status == 401 || *status == 403)) key_refused_.store(true);
}

Unsent DataSync::unsent() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return unsent_;
}

std::optional<std::size_t> DataSync::SyncImpressions(bool periodic) {
    if (recorder_->consent() != Consent::kGranted) return 0;
    auto send_lock = LockSend(impressions_send_mutex_);
    if (!send_lock.owns_lock()) return std::nullopt;
    // A retry only when the failed bulk is still there: consent declined in between discards it, and the fresh
    // data taken instead gets its own retry.
    const bool retry_due = periodic && impressions_retry_pending_.load();
    bool from_retry = false;
    auto batch =
        recorder_->TakeImpressions(std::max<std::size_t>(config_.impressions_bulk_size, 1), retry_due, &from_retry);
    const bool retrying = retry_due && from_retry;
    if (batch.empty()) {
        impressions_retry_pending_.store(false);
        return 0;
    }
    const std::size_t n = batch.size();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        unsent_.impressions += n;
    }
    std::optional<std::size_t> result = n;
    bool kept = false;  // a failed bulk is back in the queue, waiting for its retry
    try {
        senders_.impressions(batch);
        config_.logger.Debug("Posted " + std::to_string(n) + " impressions.");
    } catch (const ApiError& e) {
        if (IsPermanent(e)) {
            config_.logger.Error("The server rejected " + std::to_string(n) + " impressions (" + e.what() +
                                 "); they are dropped");
            recorder_->telemetry().RecordCounter(Counter::kImpressionsDropped, static_cast<std::int64_t>(n));
        } else {
            NoteFailure(e);
            if (retrying) {
                // The one scheduled retry failed too.
                config_.logger.Error(std::to_string(n) + " impressions were dropped: the retry of their post failed (" +
                                     e.what() + ")");
                recorder_->telemetry().RecordCounter(Counter::kImpressionsDropped, static_cast<std::int64_t>(n));
            } else {
                const std::size_t dropped = recorder_->RequeueImpressions(std::move(batch));
                recorder_->telemetry().RecordCounter(Counter::kImpressionsDropped, static_cast<std::int64_t>(dropped));
                result = std::nullopt;
                kept = true;
                config_.logger.Warning(
                    "Posting " + std::to_string(n) + " impressions failed (" + e.what() +
                    (periodic ? "); they are retried once with the next scheduled post"
                              : "); they stay queued for the next post") +
                    (dropped > 0 ? " (" + std::to_string(dropped) + " dropped: the queue is full)" : "") + ".");
            }
        }
    }
    impressions_retry_pending_.store(kept);
    std::lock_guard<std::mutex> lock(mutex_);
    unsent_.impressions -= std::min(unsent_.impressions, n);
    return result;
}

std::optional<std::size_t> DataSync::SyncEvents(bool periodic) {
    if (recorder_->consent() != Consent::kGranted) return 0;
    auto send_lock = LockSend(events_send_mutex_);
    if (!send_lock.owns_lock()) return std::nullopt;
    // A retry only when the failed bulk is still there: consent declined in between discards it, and the fresh
    // data taken instead gets its own retry.
    const bool retry_due = periodic && events_retry_pending_.load();
    bool from_retry = false;
    auto batch = recorder_->TakeEvents(std::max<std::size_t>(config_.events_bulk_size, 1), retry_due, &from_retry);
    const bool retrying = retry_due && from_retry;
    if (batch.empty()) {
        events_retry_pending_.store(false);
        return 0;
    }
    const std::size_t n = batch.size();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        unsent_.events += n;
    }
    std::optional<std::size_t> result = n;
    bool kept = false;  // a failed bulk is back in the queue, waiting for its retry
    try {
        senders_.Events(batch);
        config_.logger.Debug("Posted " + std::to_string(n) + " events.");
    } catch (const ApiError& e) {
        if (IsPermanent(e)) {
            config_.logger.Error("The server rejected " + std::to_string(n) + " events (" + e.what() +
                                 "); they are dropped");
            recorder_->telemetry().RecordCounter(Counter::kEventsDropped, static_cast<std::int64_t>(n));
        } else {
            NoteFailure(e);
            if (retrying) {
                // The one scheduled retry failed too.
                config_.logger.Error(std::to_string(n) + " events were dropped: the retry of their post failed (" +
                                     e.what() + ")");
                recorder_->telemetry().RecordCounter(Counter::kEventsDropped, static_cast<std::int64_t>(n));
            } else {
                const std::size_t dropped = recorder_->RequeueEvents(std::move(batch));
                recorder_->telemetry().RecordCounter(Counter::kEventsDropped, static_cast<std::int64_t>(dropped));
                result = std::nullopt;
                kept = true;
                config_.logger.Warning(
                    "Posting " + std::to_string(n) + " events failed (" + e.what() +
                    (periodic ? "); they are retried once with the next scheduled post"
                              : "); they stay queued for the next post") +
                    (dropped > 0 ? " (" + std::to_string(dropped) + " dropped: the queue is full)" : "") + ".");
            }
        }
    }
    events_retry_pending_.store(kept);
    std::lock_guard<std::mutex> lock(mutex_);
    unsent_.events -= std::min(unsent_.events, n);
    return result;
}

bool DataSync::SyncCounts() {
    if (recorder_->consent() != Consent::kGranted) return true;
    auto send_lock = LockSend(counts_send_mutex_);
    if (!send_lock.owns_lock()) return false;
    auto counts = recorder_->PopCounts();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        unsent_.counts = counts.size();
    }
    if (counts.empty()) return true;
    try {
        senders_.Counts(counts);
    } catch (const ApiError& e) {
        if (!IsPermanent(e)) {
            NoteFailure(e);
            config_.logger.Warning(std::string("Posting impression counts failed (") + e.what() +
                                   "); they are kept for the next push.");
            recorder_->RestoreCounts(counts);
            return false;
        }
        config_.logger.Error(std::string("The server rejected impression counts (") + e.what() + "); they are dropped");
    }
    std::lock_guard<std::mutex> lock(mutex_);
    unsent_.counts = 0;
    return true;
}

bool DataSync::SyncUniqueKeys() {
    if (recorder_->consent() != Consent::kGranted) return true;
    auto send_lock = LockSend(unique_keys_send_mutex_);
    if (!send_lock.owns_lock()) return false;
    auto popped = recorder_->PopUniqueKeys();
    std::size_t keys = 0;
    for (const auto& entry : popped) keys += entry.second.size();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        unsent_.unique_keys = keys;
    }
    bool ok = true;
    const auto bodies = config_.flavor->UniqueKeys().Bulks(std::move(popped), kUniqueKeysMaxBulkSize);
    for (const auto& body : bodies) {
        try {
            senders_.UniqueKeys(body);
        } catch (const ApiError& e) {
            if (IsPermanent(e)) {
                config_.logger.Error(std::string("The server rejected unique keys (") + e.what() +
                                     "); they are dropped");
            } else {
                NoteFailure(e);
                config_.logger.Warning(std::string("Posting unique keys failed (") + e.what() +
                                       "); they are kept for the next push.");
                recorder_->RestoreUniqueKeys(body);
                ok = false;
            }
        }
    }
    if (ok) {
        std::lock_guard<std::mutex> lock(mutex_);
        unsent_.unique_keys = 0;
    }
    return ok;
}

void DataSync::SyncStats() {
    const auto snap = storage_->snapshot();
    const StorageCounts counts{snap->FlagCount(), snap->SegmentCount(), snap->SegmentKeyCount()};
    if (config_.logger.Enabled(LogLevel::kInfo)) {
        const auto [impressions, events] = recorder_->Pending();
        config_.logger.Info("status", "Status: " + (status_source_ ? status_source_() + " " : std::string()) +
                                          "flags=" + std::to_string(counts.flags) +
                                          " segments=" + std::to_string(counts.segments) + " queued_impressions=" +
                                          std::to_string(impressions) + " queued_events=" + std::to_string(events));
    }
    const core::Json body = recorder_->telemetry().PopUsageStats(counts);
    try {
        senders_.Usage(body);
    } catch (const ApiError& e) {
        config_.logger.Warning(std::string("Posting usage telemetry failed (") + e.what() + "); it is dropped.");
    }
}

void DataSync::StartConfig() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (config_due_ || config_sent_) return;
        config_due_ = true;
        unsent_.init_config = true;
    }
    recorder_->signals().Notify(FlushSignals::kConfig);
}

bool DataSync::PostConfigWithRetry(Clock::time_point deadline, const StopSignal* stop) {
    Millis delay{500};
    std::string last_error;
    for (int attempt = 0; attempt < 3; ++attempt) {
        try {
            senders_.config(recorder_->telemetry().ConfigStats(config_));
            last_error.clear();
            break;
        } catch (const ApiError& e) {
            if (IsPermanent(e)) {
                config_.logger.Error(std::string("The server rejected the init config (") + e.what() +
                                     "); it is dropped");
                last_error.clear();
                break;
            }
            last_error = e.what();
        }
        if (attempt == 2) break;
        if (stop != nullptr) {
            // Stopping: no more tries, and no waiting for the next one.
            if (stop->StopRequested()) break;
            const auto left = std::chrono::duration_cast<Millis>(deadline - Clock::now());
            if (left.count() <= 0 || stop->WaitFor(std::min(delay, left))) break;
        } else if (!SleepBefore(deadline, delay)) {
            break;
        }
        delay *= 2;
    }
    // The post is attempted once (up to 3 tries); a later flush does not add attempts.
    std::lock_guard<std::mutex> lock(mutex_);
    config_due_ = false;
    config_sent_ = true;
    unsent_.init_config = false;
    if (!last_error.empty()) {
        config_.logger.Error("Error posting init config: " + last_error);
        return false;
    }
    return true;
}

template <typename F>
bool DataSync::Drain(F&& sync) {
    while (true) {
        const std::optional<std::size_t> n = sync();
        if (!n) return false;
        if (*n == 0) return true;
    }
}

void DataSync::RunPeriodic(const StopSignal& stop) {
    auto impressions = [](DataSync* d) { d->SyncImpressions(true); };
    auto events = [](DataSync* d) { d->SyncEvents(true); };
    auto counts = [](DataSync* d) { d->SyncCounts(); };
    auto keys = [](DataSync* d) { d->SyncUniqueKeys(); };
    auto clear = [](DataSync* d) { d->recorder_->ClearUniqueKeysFilter(); };
    auto stats = [](DataSync* d) { d->SyncStats(); };
    struct Periodic {
        Millis period;
        unsigned early;  // FlushSignals bits that run it now
        void (*run)(DataSync*);
        // True while a failed bulk waits for its retry: only the schedule runs the task then, not a signal.
        bool (*retry_pending)(const DataSync*);
        Clock::time_point next;
    };
    auto impressions_pending = [](const DataSync* d) { return d->impressions_retry_pending_.load(); };
    auto events_pending = [](const DataSync* d) { return d->events_retry_pending_.load(); };
    const auto start = Clock::now();
    std::array<Periodic, 6> tasks = {{
        {config_.impressions_refresh_rate, FlushSignals::kImpressions, impressions, impressions_pending, {}},
        {config_.events_push_rate, FlushSignals::kEvents, events, events_pending, {}},
        {config_.impressions_count_refresh_rate, 0, counts, nullptr, {}},
        {config_.unique_keys_refresh_rate, FlushSignals::kUniqueKeys, keys, nullptr, {}},
        {config_.unique_keys_clear_rate, 0, clear, nullptr, {}},
        {config_.metrics_refresh_rate, 0, stats, nullptr, {}},
    }};
    for (auto& t : tasks) t.next = start + t.period;  // Periods are positive: see RuntimeConfig::NormalizeRates.
    if (config_.events_first_push_window > Millis(0)) {
        tasks[1].next = start + std::min(tasks[1].period, std::max(config_.events_first_push_window, Millis(1)));
    }
    while (!stop.StopRequested()) {
        Clock::time_point due = Clock::time_point::max();
        for (const auto& t : tasks) due = std::min(due, t.next);
        const unsigned signals = recorder_->signals().WaitUntil(due);
        if ((signals & FlushSignals::kStop) != 0 || stop.StopRequested()) return;
        if ((signals & FlushSignals::kConfig) != 0) PostConfigWithRetry(Clock::now() + Millis(10'000), &stop);
        const auto now = Clock::now();
        for (auto& t : tasks) {
            // What is still queued is left to the flush on stop.
            if (stop.StopRequested()) return;
            const bool signalled = (signals & t.early) != 0 && !(t.retry_pending && t.retry_pending(this));
            if (now >= t.next || signalled) {
                t.run(this);
                // A slow run delays the next one.
                t.next = Clock::now() + t.period;
            }
        }
    }
}

bool DataSync::FlushNow(Clock::time_point deadline) {
    // What is queued now is what this flush owes: data recorded while it runs belongs to the next one, or
    // a busy application would keep it draining until the deadline.
    const std::pair<std::size_t, std::size_t> queued = recorder_->Pending();
    auto drain_until = [&](auto&& sync, std::size_t owed) {
        std::size_t sent = 0;
        while (Clock::now() < deadline) {
            const std::optional<std::size_t> n = sync();
            if (!n) return false;
            sent += *n;
            if (*n == 0 || sent >= owed) return true;
        }
        return false;
    };
    // The four kinds go out side by side, so one that stalls cannot use up the time of the others,
    // and each runs under the deadline, so a stalled request ends when the caller's time is up.
    const std::array<std::function<bool()>, 4> kinds = {
        [&] { return drain_until([&] { return SyncImpressions(); }, queued.first); },
        [&] { return drain_until([&] { return SyncEvents(); }, queued.second); },
        [&] { return SyncCounts(); },
        [&] { return SyncUniqueKeys(); },
    };
    static constexpr std::array<const char*, 4> kLabels = {"impressions", "events", "counts", "unique keys"};
    std::array<bool, 4> delivered{};
    std::vector<std::function<void()>> jobs;
    for (std::size_t i = 0; i < kinds.size(); ++i) {
        jobs.push_back([&, i] {
            try {
                const ScopedRequestDeadline limit(deadline);
                delivered[i] = kinds[i]();
            } catch (const std::exception& e) {
                config_.logger.Error(std::string("Flush failed: ") + kLabels[i] + ": " + e.what());
                delivered[i] = false;
            }
        });
    }
    RunConcurrently(jobs);
    return std::all_of(delivered.begin(), delivered.end(), [](bool ok) { return ok; });
}

bool DataSync::FlushAll(Clock::time_point deadline, std::string* failures) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        unsent_.impressions = 0;
        unsent_.events = 0;
    }
    key_refused_.store(false);
    auto retry = [&](auto&& once) {
        Millis delay = kFlushRetryMin;
        while (!once()) {
            if (key_refused_.load() || !SleepBefore(deadline, delay)) return false;
            delay = std::min(delay * 2, kFlushRetryMax);
        }
        return true;
    };
    bool due = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        due = config_due_;
    }
    // Each kind is sent on its own thread, so a slow endpoint does not hold up the others.
    std::array<bool, 5> results{true, true, true, true, true};
    // A job whose thread cannot start runs on this thread (see RunConcurrently).
    static constexpr std::array<const char*, 5> kLabels = {"impressions", "events", "counts", "unique keys",
                                                           "init config"};
    std::array<std::string, 5> errors;
    std::vector<std::function<void()>> jobs;
    auto guarded = [&](std::size_t i, std::function<bool()> send) {
        jobs.push_back(
            [&, i, send = std::move(send)] { results[i] = SendCatching(kLabels[i], send, key_refused_, errors[i]); });
    };
    guarded(0, [&] { return retry([&] { return Drain([&] { return SyncImpressions(); }); }); });
    guarded(1, [&] { return retry([&] { return Drain([&] { return SyncEvents(); }); }); });
    guarded(2, [&] { return retry([&] { return SyncCounts(); }); });
    guarded(3, [&] { return retry([&] { return SyncUniqueKeys(); }); });
    if (due) guarded(4, [&] { return PostConfigWithRetry(deadline); });
    RunConcurrently(jobs);
    std::string failed = JoinErrors(errors);
    if (failures != nullptr) {
        *failures = std::move(failed);
    } else if (!failed.empty()) {
        config_.logger.Error("Flush failed: " + failed);
    }
    // A failed init config is already reported; only the deadline makes it count as unsent.
    const bool ok = results[0] && results[1] && results[2] && results[3] && (!due || Clock::now() < deadline);
    recorder_->telemetry().RecordSessionLength(std::chrono::duration_cast<Millis>(Clock::now() - started_at_).count());
    if (Clock::now() < deadline) SyncStats();
    return ok;
}

}  // namespace split::runtime
