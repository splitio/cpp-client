#include "runtime/sync.hpp"

#include <algorithm>
#include <atomic>
#include <deque>
#include <optional>
#include <random>
#include <system_error>
#include <thread>
#include <vector>

#include "core/error.hpp"
#include "runtime/thread_start.hpp"

namespace split::runtime {

namespace {

// One generator per thread, seeded once. `random_device` can throw on some embedded targets, so
// fall back to the clock; the jitter only has to differ between devices, not be unpredictable.
std::mt19937& JitterGenerator() {
    thread_local std::mt19937 generator([] {
        try {
            return std::random_device{}();
        } catch (const std::exception&) {
            return static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count());
        }
    }());
    return generator;
}

}  // namespace

Millis Backoff::NextWait() {
    const unsigned shift = std::min(attempt_, 30u);
    ++attempt_;
    const auto factor = static_cast<Millis::rep>(1) << shift;
    const Millis wait =
        (base_.count() > 0 && factor > max_.count() / base_.count()) ? max_ : std::min(base_ * factor, max_);
    if (!jitter_ || wait.count() < 2) return wait;
    const Millis::rep half = wait.count() / 2;
    return Millis(half + std::uniform_int_distribution<Millis::rep>(0, wait.count() - half)(JitterGenerator()));
}

SyncContext::SyncContext(std::shared_ptr<InMemoryStorage> storage, std::shared_ptr<SplitsApi> splits, EventSink sink,
                         std::shared_ptr<Health> health, SyncTimings timings, core::ParseOptions parse_options,
                         Logger logger, std::shared_ptr<StopSignal> stop)
    : storage_(std::move(storage)),
      splits_(std::move(splits)),
      sink_(std::move(sink)),
      health_(std::move(health)),
      timings_(timings),
      parse_options_(std::move(parse_options)),
      logger_(logger.WithComponent("sync")),
      stop_(std::move(stop)) {}

void SyncContext::Emit(InternalEvent event, const NameSet& names) const {
    if (sink_) sink_(event, names);
}

void SyncContext::EmitKeySegments(const std::string& key, const NameSet& names) const {
    if (key_sink_) {
        key_sink_(key, names);
    } else {
        Emit(InternalEvent::kSegmentsUpdated, names);
    }
}

FetchOptions SyncContext::FlagOptions(std::optional<std::int64_t> till, FetchTrigger trigger) const {
    return FetchOptions{trigger == FetchTrigger::kStreaming, till, storage_->flag_sets_filter().QueryValue()};
}

namespace {

// ` ("name")` when the raw definition has a name, for the parse warnings.
std::string NameSuffix(const core::Json& raw) {
    if (raw.is_object() && raw.contains("name") && raw["name"].is_string()) {
        return " (\"" + raw["name"].get<std::string>() + "\")";
    }
    return "";
}

// Up to `max` names, comma separated, then "(+N more)": a log line names what changed without growing with the
// whole definition set.
std::string NameList(const NameSet& names, std::size_t max = 10) {
    std::string out;
    std::size_t i = 0;
    for (const auto& name : names) {  // a std::set, so sorted
        if (i == max) break;
        if (i++ != 0) out += ", ";
        out += name;
    }
    if (names.size() > max) out += " (+" + std::to_string(names.size() - max) + " more)";
    return out;
}

}  // namespace

namespace {

std::string ParseFailure(const char* what, const core::Json& raw, const char* reason, const char* consequence) {
    const std::string name = NameSuffix(raw);
    return std::string(what) + name + " could not be parsed (" + reason + "); " +
           (name.empty() ? "it is skipped" : consequence) + ".";
}

}  // namespace

std::optional<core::Flag> SyncContext::ParseFlag(const core::Json& raw, const char* consequence) const {
    try {
        return core::Flag::FromJson(raw, parse_options_);
    } catch (const std::exception& e) {
        logger_.Error(ParseFailure("Feature flag", raw, e.what(), consequence));
        return std::nullopt;
    }
}

std::optional<core::RuleBasedSegment> SyncContext::ParseRbs(const core::Json& raw, const char* consequence) const {
    try {
        return core::RuleBasedSegment::FromJson(raw, parse_options_);
    } catch (const std::exception& e) {
        logger_.Error(ParseFailure("Rule-based segment", raw, e.what(), consequence));
        return std::nullopt;
    }
}

namespace {

// The definitions of a page that parse. One that does not parse is replaced by an archived entry of the same
// name, so the page's change number does not leave an older definition of it in service (the parser logs why);
// without a name there is nothing to replace and it is skipped.
template <typename T, typename Raw, typename Parse>
std::vector<T> ParseAll(const std::vector<Raw>& raws, Parse&& parse) {
    std::vector<T> out;
    for (const auto& raw : raws) {
        if (auto parsed = parse(raw)) {
            out.push_back(std::move(*parsed));
            continue;
        }
        const auto name = raw.is_object() && raw.contains("name") && raw["name"].is_string()
                              ? std::optional<std::string>(raw["name"].template get<std::string>())
                              : std::nullopt;
        if (!name) continue;
        T archived;
        archived.name = *name;
        archived.status = core::Status::kArchived;
        if (raw.contains("changeNumber") && raw["changeNumber"].is_number_integer()) {
            archived.change_number = raw["changeNumber"].template get<std::int64_t>();
        }
        out.push_back(std::move(archived));
    }
    return out;
}

}  // namespace

FlagsFetch SyncContext::FetchPage(std::int64_t cn, std::int64_t rbs_cn, const FetchOptions& options) {
    try {
        return splits_->Fetch(cn, rbs_cn, options);
    } catch (const ApiError& e) {
        // One failed fetch is reported once, by the caller that gives up on it (SyncAll, Runtime::RunSync, the polling
        // loop or the streaming worker); this layer logs at DEBUG.
        if (e.status() == 414) {
            logger_.Debug("Exception caught: the amount of flag sets provided are big causing uri length error.");
            throw SyncError(SyncError::Kind::kUriTooLong, "URI is too long due to FlagSets count");
        }
        // Destroy() cut the request short: the sync ends, and there is nothing to report.
        if (!stop().StopRequested()) {
            logger_.Debug(std::string("Exception raised while fetching feature flags: ") + e.what());
        }
        const bool client_error = e.status() && IsClientErrorStatus(*e.status());
        throw SyncError(client_error ? SyncError::Kind::kClientError : SyncError::Kind::kApi, e.what());
    }
}

void SyncContext::ReportFlagUpdates(const SplitChanges& changes, bool storage_replaced, const NameSet& changed,
                                    bool rbs_changed) {
    if (!changed.empty() && logger_.Enabled(LogLevel::kInfo)) {
        logger_.Info("Feature flags updated to change number " + std::to_string(changes.ff.t) +
                     (storage_replaced ? " (storage replaced)" : "") + ": " + std::to_string(changed.size()) +
                     " changed: " + NameList(changed) + ".");
    }
    if (rbs_changed) {
        logger_.Info("Rule-based segments updated to change number " + std::to_string(changes.rbs.t) + ".");
    }
    if (!changed.empty()) Emit(InternalEvent::kFlagsUpdated, changed);
    if (rbs_changed) Emit(InternalEvent::kRuleBasedSegmentsUpdated, {});
}

std::tuple<std::int64_t, std::int64_t, NameSet> SyncContext::FetchFlagsUntil(const FetchOptions& options,
                                                                             std::optional<std::int64_t> till,
                                                                             std::optional<std::int64_t> rbs_till) {
    NameSet segments;
    while (true) {
        FlagLock lock(*this);
        const auto snap = storage_->snapshot();
        const std::int64_t cn = snap->flag_change_number();
        const std::int64_t rbs_cn = snap->RuleBasedSegmentChangeNumber();
        if ((till && *till < cn) || (rbs_till && *rbs_till < rbs_cn)) return {cn, rbs_cn, segments};
        FlagsFetch fetched = FetchPage(cn, rbs_cn, options);
        const SplitChanges& changes = fetched.changes;
        auto [rbs_segments, rbs_changed] = storage_->UpdateRuleBasedSegments(
            ParseAll<core::RuleBasedSegment>(
                changes.rbs.d,
                [this](const auto& raw) {
                    return ParseRbs(raw,
                                    "it is removed until a valid definition arrives, so flags that use it evaluate to "
                                    "control");
                }),
            changes.rbs.t, fetched.clear_storage);
        auto [flag_segments, changed] = storage_->UpdateFlags(
            ParseAll<core::Flag>(changes.ff.d,
                                 [this](const auto& raw) {
                                     return ParseFlag(
                                         raw,
                                         "it is removed until a valid definition arrives, so it evaluates to control "
                                         "or its fallback treatment");
                                 }),
            changes.ff.t, fetched.clear_storage);
        if (cache_) cache_->RecordFlags(changes, fetched.clear_storage);
        lock.Release();  // Event callbacks must not run under the fetch lock.
        if (cache_) cache_->SaveIfDue(false, NowMs());
        segments.insert(flag_segments.begin(), flag_segments.end());
        segments.insert(rbs_segments.begin(), rbs_segments.end());
        ReportFlagUpdates(changes, fetched.clear_storage, changed, rbs_changed);
        if (changes.ff.t == changes.ff.s && changes.rbs.t == changes.rbs.s) {
            return {changes.ff.t, changes.rbs.t, segments};
        }
        if (stop_->StopRequested()) return {changes.ff.t, changes.rbs.t, segments};
    }
}

void SyncContext::KillLocally(const std::string& name, const std::string& default_treatment,
                              std::int64_t change_number) {
    {
        std::lock_guard<std::mutex> lock(pending_kills_mutex_);
        auto [it, inserted] = pending_kills_.try_emplace(name);
        if (inserted || change_number >= it->second.change_number) {
            it->second = PendingKill{change_number, default_treatment};
        }
    }
    // A holder that keeps the lock applies the kill when it releases it.
    FlagLock lock(*this, std::try_to_lock);
}

void SyncContext::ReleaseFlagLock(std::unique_lock<std::mutex>& lock) {
    while (true) {
        std::unordered_map<std::string, PendingKill> kills;
        {
            std::lock_guard<std::mutex> pending(pending_kills_mutex_);
            kills.swap(pending_kills_);
        }
        NameSet killed;
        for (const auto& [name, kill] : kills) {
            if (storage_->KillLocally(name, kill.default_treatment, kill.change_number)) {
                logger_.Info("Feature flag " + name + " killed (change number " + std::to_string(kill.change_number) +
                             "): it now returns its default treatment " + kill.default_treatment + ".");
                killed.insert(name);
                if (cache_) cache_->RecordKill(name, kill.default_treatment, kill.change_number);
            }
        }
        lock.unlock();
        if (cache_ && !killed.empty()) cache_->SaveIfDue(false, NowMs());
        if (!killed.empty()) Emit(InternalEvent::kFlagsUpdated, killed);
        {
            std::lock_guard<std::mutex> pending(pending_kills_mutex_);
            if (pending_kills_.empty()) return;
        }
        // A kill queued while the lock was held; apply it unless another holder will.
        if (!lock.try_lock()) return;
    }
}

SyncContext::FlagSyncAttempt SyncContext::AttemptFlagSync(const FetchOptions& options, std::optional<std::int64_t> till,
                                                          std::optional<std::int64_t> rbs_till) {
    Backoff backoff(timings_.on_demand_base, timings_.flags_on_demand_max);
    FlagSyncAttempt out;
    out.remaining = timings_.on_demand_retries;
    while (true) {
        if (out.remaining > 0) --out.remaining;
        auto [cn, rbs_cn, found] = FetchFlagsUntil(options, till, rbs_till);
        out.change_number = cn;
        out.segments.insert(found.begin(), found.end());
        if ((!till || *till <= cn) && (!rbs_till || *rbs_till <= rbs_cn)) {
            out.ok = true;
            return out;
        }
        if (out.remaining == 0 || stop_->WaitFor(backoff.NextWait())) return out;
    }
}

NameSet SyncContext::SynchronizeFlags(std::optional<std::int64_t> till, std::optional<std::int64_t> rbs_till,
                                      FetchTrigger trigger) {
    const unsigned retries = timings_.on_demand_retries;
    FlagSyncAttempt first = AttemptFlagSync(FlagOptions(std::nullopt, trigger), till, rbs_till);
    if (first.ok) {
        logger_.Debug("Refresh completed in " + std::to_string(retries - first.remaining) + " attempts.");
        health_->RecordSuccess(Resource::kFlags);
        return std::move(first.segments);
    }
    FlagSyncAttempt bypass = AttemptFlagSync(FlagOptions(first.change_number, trigger), till, rbs_till);
    first.segments.insert(bypass.segments.begin(), bypass.segments.end());
    if (bypass.ok) {
        logger_.Debug("Refresh completed bypassing the CDN in " + std::to_string(retries - bypass.remaining) +
                      " attempts.");
        health_->RecordSuccess(Resource::kFlags);
    } else {
        logger_.Warning("Feature flags did not reach " +
                        (till ? "change number " + std::to_string(*till) : std::string("the latest change number")) +
                        " after " + std::to_string(retries - bypass.remaining) +
                        " attempts with the CDN bypassed (stored " + std::to_string(bypass.change_number) +
                        "); the next poll or update tries again.");
    }
    return std::move(first.segments);
}

void SyncContext::SynchronizeSplits(std::optional<std::int64_t> till, std::optional<std::int64_t> rbs_till,
                                    bool sync_segments, FetchTrigger trigger) {
    logger_.Debug("Starting feature flags synchronization");
    NameSet segments;
    try {
        segments = SynchronizeFlags(till, rbs_till, trigger);
    } catch (const SyncError& e) {
        logger_.Debug(e.kind() == SyncError::Kind::kUriTooLong ? "Failed syncing feature flags due to long URI"
                                                               : "Failed syncing feature flags");
        throw;
    }
    if (sync_segments) segment_feed_->SynchronizeNew(std::move(segments));
}

SyncAllResult SyncContext::SyncAll(bool retry) {
    Backoff backoff(timings_.sync_all_base, timings_.sync_all_max, timings_.sync_all_jitter);
    unsigned attempts = 0;
    while (true) {
        ++attempts;
        try {
            SynchronizeSplits(std::nullopt, std::nullopt, false);
            segment_feed_->SynchronizeInitial();
            if (!synced_.exchange(true) && on_synced_) on_synced_();
            return SyncAllResult::kSynced;
        } catch (const SyncError& e) {
            // The caller reports the result (Runtime::RunSync stops on a long URI); each attempt that fails is a
            // WARNING with its cause.
            if (e.kind() == SyncError::Kind::kUriTooLong) {
                logger_.Debug("URI too long exception caught, aborting retries");
                return SyncAllResult::kUriTooLong;
            }
            const bool rejected = e.kind() == SyncError::Kind::kClientError;
            logger_.Warning(std::string("Synchronizing feature flags and segments failed (") + e.what() + ")" +
                            (!retry     ? "."
                             : rejected ? "; the request was rejected, so it is not retried until the next poll."
                                        : "; retrying with backoff."));
            if (!retry || rejected) break;
        }
        if (stop_->WaitFor(backoff.NextWait())) break;
    }
    logger_.Debug("Could not correctly synchronize feature flags and segments after " + std::to_string(attempts) +
                  " attempts.");
    return SyncAllResult::kFailed;
}

void SyncContext::Poll(Millis flags_every, Millis segments_every) { Poll(flags_every, segments_every, *stop_); }

namespace {

// A thread that is stopped and joined when the scope ends, however it ends. A std::thread destroyed
// while joinable ends the process, so an exception must not be able to skip the join.
class ScopedThread {
public:
    ScopedThread(std::shared_ptr<StopSignal> done, std::thread thread)
        : done_(std::move(done)), thread_(std::move(thread)) {}
    ScopedThread(const ScopedThread&) = delete;
    ScopedThread& operator=(const ScopedThread&) = delete;
    ~ScopedThread() {
        done_->RequestStop();
        if (thread_.joinable()) thread_.join();
    }

private:
    std::shared_ptr<StopSignal> done_;
    std::thread thread_;
};

}  // namespace

namespace {
constexpr const char* kUriTooLongPollMessage =
    "Polling feature flags failed: the configured flag sets make the request URI too long (HTTP 414); configure "
    "fewer or shorter flag sets.";
}  // namespace

void SyncContext::PollFlagsOnce(const StopSignal& stop) {
    // The polling loop is the outermost caller here, so it reports a failed poll (the next period tries again).
    if (!synced_.load()) {
        if (SyncAll(false) == SyncAllResult::kUriTooLong) logger_.Error(kUriTooLongPollMessage);
        return;
    }
    try {
        SynchronizeSplits(std::nullopt, std::nullopt, true);
    } catch (const SyncError& e) {
        // Destroy() cut the request short: there is nothing to report.
        if (stop.StopRequested() || stop_->StopRequested()) return;
        logger_.Error(e.kind() == SyncError::Kind::kUriTooLong
                          ? kUriTooLongPollMessage
                          : std::string("Polling feature flags failed (") + e.what() + "); retrying at the next poll.");
    }
}

void SyncContext::Poll(Millis flags_every, Millis segments_every, StopSignal& stop) {
    // Callers pass positive periods (RuntimeConfig::NormalizeRates); the floor only guards a direct caller.
    flags_every = ClampDuration(std::max(flags_every, Millis(1)));
    segments_every = ClampDuration(std::max(segments_every, Millis(1)));
    // Stops with `stop`, or when this function ends (normally or by an exception).
    const auto done = stop.Child();
    // Nothing may leave the segment polling: the next period tries again.
    auto poll_segments = [this] {
        try {
            segment_feed_->Synchronize(std::nullopt);
        } catch (const std::exception& e) {
            logger_.Error(std::string("Polling segments failed (") + e.what() + "); retrying at the next poll.");
        } catch (...) {
            logger_.Error("Polling segments failed (unknown exception); retrying at the next poll.");
        }
    };
    auto poll_flags = [this, &stop] { PollFlagsOnce(stop); };
    std::optional<ScopedThread> segments;
    try {
        segments.emplace(done, StartThread([done, segments_every, poll_segments, this] {
                             while (!done->WaitFor(segments_every) && !stop_->StopRequested()) poll_segments();
                         }));
    } catch (const std::system_error&) {
        logger_.Warning("Could not start the segments polling thread; polling segments on the flags thread.");
    }
    if (segments) {
        while (!stop.WaitFor(flags_every) && !stop_->StopRequested()) poll_flags();
        return;
    }
    // No thread for the segments: one loop runs both, each on its own period.
    const auto tick = std::min(flags_every, segments_every);
    auto next_flags = std::chrono::steady_clock::now() + flags_every;
    auto next_segments = std::chrono::steady_clock::now() + segments_every;
    while (!stop.WaitFor(tick) && !stop_->StopRequested()) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= next_flags) {
            poll_flags();
            next_flags = std::chrono::steady_clock::now() + flags_every;
        }
        if (now >= next_segments) {
            poll_segments();
            next_segments = std::chrono::steady_clock::now() + segments_every;
        }
    }
}

}  // namespace split::runtime
