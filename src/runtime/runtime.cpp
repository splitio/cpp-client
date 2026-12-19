#include "runtime/runtime.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <system_error>
#include <utility>

#include "runtime/delivery.hpp"
#include "runtime/flavor.hpp"
#include "runtime/http.hpp"
#include "runtime/push.hpp"
#include "runtime/thread_start.hpp"

namespace split::runtime {

namespace {

// How flags and rule-based segments are parsed: the flavor decides how attribute rules read values.
core::ParseOptions ParseOptionsFor(const Flavor& flavor) {
    core::ParseOptions options;
    options.attribute_rules = flavor.attribute_rules();
    return options;
}

// The flavor can only shorten the first-sync wait, so a test or caller that asks for less keeps it.
SyncTimings ForFlavor(SyncTimings timings, const Flavor& flavor) {
    const Flavor::InitialSyncRetry retry = flavor.InitialSyncRetryPolicy();
    timings.sync_all_max = std::min(timings.sync_all_max, retry.max_wait);
    timings.sync_all_jitter = timings.sync_all_jitter || retry.jitter;
    return timings;
}

// The body of a background thread. An exception leaving a std::thread ends the host process, so one that gets this
// far is logged at ERROR with what stops working, and the thread ends.
template <typename F>
void RunThread(const Logger& logger, const char* thread, const char* consequence, F&& body) noexcept {
    try {
        body();
    } catch (const std::exception& e) {
        logger.Error(std::string("The ") + thread + " thread stopped on an unexpected error (" + e.what() + "); " +
                     consequence);
    } catch (...) {
        logger.Error(std::string("The ") + thread + " thread stopped on an unknown error; " + consequence);
    }
}

}  // namespace

Runtime::Runtime(RuntimeConfig config, EventSink sink, SyncTimings timings)
    : config_(std::move(config).Normalized()),
      sink_(std::move(sink)),
      timings_(ForFlavor(timings, *config_.flavor)),
      created_at_(std::chrono::steady_clock::now()),
      storage_(config_.flavor->MakeStorage(FlagSetsFilter(config_.flag_sets_filter))),
      health_(std::make_shared<Health>()),
      telemetry_(std::make_shared<TelemetryStorage>()),
      recorder_(std::make_shared<Recorder>(config_, telemetry_)),
      stop_(std::make_shared<StopSignal>()),
      abort_sync_(std::make_shared<std::atomic<bool>>(false)),
      abort_delivery_(std::make_shared<std::atomic<bool>>(false)) {}

Runtime::~Runtime() { stop(); }

void Runtime::OnPushTelemetry(std::function<void(const PushTelemetry&)> sink) {
    std::lock_guard<std::mutex> lock(mutex_);
    push_telemetry_ = std::move(sink);
}

void Runtime::OnReady(ReadyCallback callback) {
    std::lock_guard<std::mutex> lock(mutex_);
    ready_callback_ = std::move(callback);
}

void Runtime::OnMembershipsLoaded(std::function<void(const std::string&)> callback) {
    std::lock_guard<std::mutex> lock(mutex_);
    memberships_loaded_callback_ = std::move(callback);
}

void Runtime::OnKeySegmentsUpdated(std::function<void(const std::string&, const NameSet&)> callback) {
    std::lock_guard<std::mutex> lock(mutex_);
    key_segments_callback_ = std::move(callback);
}

void Runtime::OnReadyFromCache(ReadyCallback callback) {
    std::lock_guard<std::mutex> lock(mutex_);
    ready_from_cache_callback_ = std::move(callback);
}

bool Runtime::IsRunning() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return Running();
}

void Runtime::Start() {
    ReadyCallback from_cache;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (started_ || stopped_) return;
        if (Prepare()) from_cache = ready_from_cache_callback_;
        started_ = true;
        flushed_ = false;
    }
    // User code runs without the lock, so the callback may call back into the SDK, even stop it.
    if (from_cache) from_cache();
    std::lock_guard<std::mutex> lock(mutex_);
    // Stopped by the callback or by another thread meanwhile: there is nothing left to run.
    if (stopped_ || stop_deferred_) return;
    sync_thread_ = std::thread([this] {
        RunThread(config_.logger, "synchronization",
                  "feature flags and segments are no longer updated. Please report this error.", [this] { RunSync(); });
    });
    delivery_thread_ = std::thread([data = data_, stop = stop_, logger = config_.logger] {
        RunThread(logger, "delivery", "impressions, events and telemetry are no longer sent. Please report this error.",
                  [&] { data->RunPeriodic(*stop); });
    });
}

bool Runtime::Prepare() {
    const HttpClient http(config_);
    const SdkMetadata metadata = SdkMetadata::FromConfig(config_);
    const HttpClient sync_http = http.Abortable(abort_sync_);
    sync_ = std::make_shared<SyncContext>(
        storage_,
        std::make_shared<SplitsApi>(sync_http.Observed(telemetry_->observer(HttpResource::kSplit)), config_.urls.sdk,
                                    metadata, config_.logger),
        sink_, health_, timings_, ParseOptionsFor(*config_.flavor), config_.logger, stop_);
    sync_->set_segment_feed(config_.flavor->MakeSegmentFeed(
        *sync_, sync_http.Observed(telemetry_->observer(HttpResource::kSegment)), config_.urls.sdk, metadata));
    sync_->segment_feed().OnMembershipsLoaded(memberships_loaded_callback_);
    sync_->set_key_sink(key_segments_callback_);
    data_ =
        std::make_shared<DataSync>(recorder_, Senders(http.Abortable(abort_delivery_), *telemetry_, config_, metadata),
                                   storage_, config_, created_at_);
    data_->SetStatusSource([health = health_] {
        const Status st = health->status();
        const std::int64_t now = NowMs();
        auto age = [&](Resource r) {
            const auto it = st.last_successful_sync.find(r);
            return it == st.last_successful_sync.end() ? std::string("never")
                                                       : std::to_string((now - it->second) / 1000) + "s_ago";
        };
        const char* mode = st.mode == SyncMode::kStreaming ? "streaming"
                           : st.mode == SyncMode::kPolling ? "polling"
                                                           : "idle";
        return std::string("ready=") + (st.ready ? "yes" : "no") + " sync=" + mode +
               " last_flags_sync=" + age(Resource::kFlags) + " last_segments_sync=" + age(Resource::kSegments);
    });
    sync_->OnSynced([this] { MarkReady(); });
    if (config_.cache && !config_.flavor->CacheIdentity().empty()) {
        std::string flag_sets;
        for (const auto& set : config_.flag_sets_filter) flag_sets += set + ",";
        cache_ = config_.flavor->MakeCache(
            *config_.cache, std::vector<std::string>{config_.sdk_key, config_.flavor->CacheIdentity(), flag_sets},
            config_.logger);
        if (!cache_) return false;
        sync_->set_cache(cache_);
        return LoadCache();
    }
    return false;
}

bool Runtime::LoadCache() {
    const auto loaded = cache_->Load(NowMs());
    if (!loaded) return false;
    std::vector<core::RuleBasedSegment> rbs;
    for (const auto& raw : loaded->rule_based_segments) {
        if (auto parsed = sync_->ParseRbs(raw, "it is not loaded from the cache")) rbs.push_back(std::move(*parsed));
    }
    std::vector<core::Flag> flags;
    for (const auto& raw : loaded->flags) {
        if (auto parsed = sync_->ParseFlag(raw, "it is not loaded from the cache")) flags.push_back(std::move(*parsed));
    }
    // Same order as a network page: rule-based segments first, memberships before flags are used.
    storage_->UpdateRuleBasedSegments(std::move(rbs), loaded->rule_based_segments_till, true);
    storage_->ReplaceMemberships(config_.flavor->CacheIdentity(), loaded->memberships);
    storage_->UpdateFlags(std::move(flags), loaded->flags_till, true);
    cache_saved_ms_.store(loaded->saved_ms);
    from_cache_.store(true);
    config_.logger.Info("cache", "Loaded " + std::to_string(storage_->snapshot()->FlagCount()) +
                                     " feature flags from the cache (saved " +
                                     std::to_string((NowMs() - loaded->saved_ms) / 1000) +
                                     " s ago); synchronizing in the background.");
    return true;
}

void Runtime::MarkReady() {
    // A stop during the sync leaves the SDK not ready.
    if (stop_->StopRequested()) return;
    health_->SetReady();
    const auto ready_ms = std::chrono::duration_cast<Millis>(std::chrono::steady_clock::now() - created_at_).count();
    telemetry_->RecordReadyTime(ready_ms);
    config_.logger.Info("SDK is ready: " + std::to_string(storage_->snapshot()->FlagCount()) +
                        " feature flags synchronized in " + std::to_string(ready_ms) + " ms.");
    data_->StartConfig();
    ReadyCallback callback;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        callback = ready_callback_;
    }
    if (callback) callback();
}

void Runtime::RunSync() {
    sync_thread_id_.store(std::this_thread::get_id());
    if (!sync_->synced()) {
        const SyncAllResult result = sync_->SyncAll(config_.retry_enabled);
        if (stop_->StopRequested()) return;
        if (result == SyncAllResult::kUriTooLong) {
            config_.logger.Error(
                "Stopping synchronization: the configured flag sets make the feature flags request URI too long "
                "(HTTP 414). The SDK will not become ready; configure fewer or shorter flag sets.");
            return;
        }
        if (result == SyncAllResult::kFailed) {
            if (!config_.sync_enabled) {
                config_.logger.Error(
                    "Initial synchronization failed and synchronization is disabled; the SDK is not ready.");
                return;
            }
            config_.logger.Warning("Initial synchronization failed; the SDK is not ready and keeps synchronizing.");
        }
    }
    if (stop_->StopRequested() || !config_.sync_enabled) return;
    // Client-side mode streams too, for the key's memberships; polling is the fallback.
    if (config_.streaming_enabled) {
        PushTelemetrySink sink;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            sink = push_telemetry_;
        }
        try {
            const HttpClient http = HttpClient(config_).Abortable(abort_sync_);
            RunStreaming(
                sync_, config_, http.Observed(telemetry_->observer(HttpResource::kToken)), http,
                [telemetry = telemetry_, sink](const PushTelemetry& event) {
                    telemetry->RecordPush(event);
                    if (sink) sink(event);
                },
                stop_);
            return;
        } catch (const HttpError& e) {
            config_.logger.Warning("sync:streaming",
                                   std::string("Could not start streaming (") + e.what() + "); using polling.");
        }
    }
    health_->SetMode(SyncMode::kPolling);
    config_.logger.Info("Synchronizing by polling: feature flags every " +
                        std::to_string(config_.features_refresh_rate.count() / 1000) + " s, segments every " +
                        std::to_string(config_.segments_refresh_rate.count() / 1000) + " s.");
    sync_->Poll(config_.features_refresh_rate, config_.segments_refresh_rate);
}

bool Runtime::AddKey(const std::string& key) {
    std::shared_ptr<SyncContext> sync;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!Running()) return false;
        sync = sync_;
    }
    return sync->segment_feed().AddKey(key);
}

bool Runtime::RemoveKey(const std::string& key) {
    std::shared_ptr<SyncContext> sync;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!Running()) return false;
        sync = sync_;
    }
    return sync->segment_feed().RemoveKey(key);
}

bool Runtime::RetireKey(const std::string& key) {
    std::shared_ptr<SyncContext> sync;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!Running()) return false;
        sync = sync_;
    }
    return sync->segment_feed().RetireKey(key);
}

bool Runtime::Flush(Millis timeout) {
    std::shared_ptr<DataSync> data;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!Running()) return false;
        data = data_;
    }
    return data->FlushNow(std::chrono::steady_clock::now() + ClampDuration(timeout));
}

namespace {

// Runs `work(deadline)` with the delivery requests aborted if it takes longer than `timeout`.
template <typename Work>
auto RunBounded(const Logger& logger, Millis timeout, std::atomic<bool>& abort_delivery, Work& work) {
    const auto deadline = std::chrono::steady_clock::now() + ClampDuration(timeout);
    std::mutex watchdog_mutex;
    std::condition_variable watchdog_cv;
    bool done = false;
    std::thread watchdog;
    try {
        watchdog = StartThread([&] {
            std::unique_lock<std::mutex> lock(watchdog_mutex);
            if (!watchdog_cv.wait_until(lock, deadline, [&] { return done; })) abort_delivery.store(true);
        });
    } catch (const std::system_error&) {
        // Without the watchdog the work still gets the deadline, but a stalled request is not aborted.
        logger.Warning("Could not start the flush watchdog thread; the flush timeout is not enforced.");
    }
    auto result = work(deadline);
    {
        std::lock_guard<std::mutex> lock(watchdog_mutex);
        done = true;
    }
    watchdog_cv.notify_all();
    if (watchdog.joinable()) watchdog.join();
    return result;
}

}  // namespace

bool Runtime::stop() {
    // From a ready callback, `stop` runs on the sync thread, which cannot join itself.
    const bool on_sync_thread = std::this_thread::get_id() == sync_thread_id_.load();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!started_ || stopped_) {
            stopped_ = true;
            return flushed_;
        }
        if (on_sync_thread) {
            stop_deferred_ = true;
        } else {
            stopped_ = true;
        }
    }
    stop_->RequestStop();
    // Callers blocked waiting for readiness must not sleep to their timeout.
    health_->Close();
    recorder_->signals().Notify(FlushSignals::kStop);
    // Nothing is lost by cutting a fetch short.
    abort_sync_->store(true);
    // The sync thread ends by itself once its callback returns, because the stop was requested. Its
    // join, and the flush, wait for a `stop` from another thread (or the destructor): the thread must
    // not be joined by itself, nor abandoned while it still runs on this object.
    if (on_sync_thread) return false;
    if (sync_thread_.joinable()) sync_thread_.join();
    sync_->segment_feed().Stop();
    if (cache_) cache_->SaveIfDue(true, NowMs());

    const auto bounded = [&](auto&& work) {
        return RunBounded(config_.logger, config_.flush_timeout, *abort_delivery_, work);
    };
    // First the delivery thread ends (it stops retrying and waiting once the stop is requested; a request
    // it has in flight is cut after the timeout). The final flush then gets a full timeout of its own, so a
    // slow or failing config post cannot use up the time the queued data needs.
    bounded([&](auto) {
        if (delivery_thread_.joinable()) delivery_thread_.join();
        return true;
    });
    abort_delivery_->store(false);
    std::string failures;
    const bool ok = bounded([&](auto deadline) { return data_->FlushAll(deadline, &failures); });
    health_->SetMode(SyncMode::kIdle);
    ReportFinalFlush(ok, failures);
    std::lock_guard<std::mutex> lock(mutex_);
    flushed_ = ok;
    return ok;
}

void Runtime::ReportFinalFlush(bool ok, const std::string& failures) {
    // One line per stop: an exception is named as the cause, and only a flush without one timed out.
    if (ok) {
        if (!failures.empty())
            config_.logger.Error("delivery", "Flushing queued data on destroy failed (" + failures + ")");
        return;
    }
    const auto [queued_impressions, queued_events] = recorder_->Pending();
    const Unsent unsent = data_->unsent();
    const std::string cause = failures.empty() ? "timed out" : "failed (" + failures + ")";
    config_.logger.Error("delivery", "Flushing queued data on destroy " + cause + "; " +
                                         std::to_string(queued_impressions + unsent.impressions) + " impressions, " +
                                         std::to_string(queued_events + unsent.events) + " events, " +
                                         std::to_string(unsent.counts) + " counts and " +
                                         std::to_string(unsent.unique_keys) + " unique keys" +
                                         (unsent.init_config ? ", and the init config," : "") + " were not sent");
}

}  // namespace split::runtime
