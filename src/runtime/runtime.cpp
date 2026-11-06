#include "runtime/runtime.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <utility>

#include "runtime/delivery.hpp"
#include "runtime/flavor.hpp"
#include "runtime/http.hpp"
#include "runtime/push.hpp"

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

}  // namespace

Runtime::Runtime(RuntimeConfig config, EventSink sink, SyncTimings timings)
    : config_(std::move(config)),
      sink_(std::move(sink)),
      timings_(ForFlavor(timings, *config_.flavor)),
      created_ms_(NowMs()),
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

void Runtime::OnReadyFromCache(ReadyCallback callback) {
    std::lock_guard<std::mutex> lock(mutex_);
    ready_from_cache_callback_ = std::move(callback);
}

bool Runtime::IsRunning() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return started_ && !stopped_;
}

void Runtime::Start() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (started_ || stopped_) return;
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
    data_ =
        std::make_shared<DataSync>(recorder_, Senders(http.Abortable(abort_delivery_), *telemetry_, config_, metadata),
                                   storage_, config_, created_ms_);
    sync_->OnSynced([this] { MarkReady(); });
    if (config_.cache && !config_.flavor->CacheIdentity().empty()) {
        std::string flag_sets;
        for (const auto& set : config_.flag_sets_filter) flag_sets += set + ",";
        cache_ = std::make_shared<DeviceCache>(
            *config_.cache, std::vector<std::string>{config_.sdk_key, config_.flavor->CacheIdentity(), flag_sets},
            config_.logger);
        sync_->set_cache(cache_);
        LoadCache();
    }
    started_ = true;
    flushed_ = false;
    sync_thread_ = std::thread([this] { RunSync(); });
    delivery_thread_ = std::thread([data = data_, stop = stop_] { data->RunPeriodic(*stop); });
}

void Runtime::LoadCache() {
    const auto loaded = cache_->Load(NowMs());
    if (!loaded) return;
    std::vector<core::RuleBasedSegment> rbs;
    for (const auto& raw : loaded->rule_based_segments) {
        if (auto parsed = sync_->ParseRbs(raw)) rbs.push_back(std::move(*parsed));
    }
    std::vector<core::Flag> flags;
    for (const auto& raw : loaded->flags) {
        if (auto parsed = sync_->ParseFlag(raw)) flags.push_back(std::move(*parsed));
    }
    // Same order as a network page: rule-based segments first, memberships before flags are used.
    storage_->UpdateRuleBasedSegments(std::move(rbs), loaded->rule_based_segments_till, true);
    storage_->ReplaceMemberships(loaded->memberships);
    storage_->UpdateFlags(std::move(flags), loaded->flags_till, true);
    from_cache_.store(true);
    config_.logger.Info("Loaded " + std::to_string(storage_->snapshot()->FlagCount()) +
                        " feature flags from the cache; synchronizing in the background.");
    if (ready_from_cache_callback_) ready_from_cache_callback_();
}

void Runtime::MarkReady() {
    // A stop during the sync leaves the SDK not ready.
    if (stop_->StopRequested()) return;
    health_->SetReady();
    telemetry_->RecordReadyTime(NowMs() - created_ms_);
    data_->StartConfig();
    ReadyCallback callback;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        callback = ready_callback_;
    }
    if (callback) callback();
}

void Runtime::RunSync() {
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
            config_.logger.Error(std::string("Could not start streaming (") + e.what() + "); using polling");
        }
    }
    health_->SetMode(SyncMode::kPolling);
    sync_->Poll(config_.features_refresh_rate, config_.segments_refresh_rate);
}

bool Runtime::Flush(Millis timeout) {
    std::shared_ptr<DataSync> data;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!started_ || stopped_) return false;
        data = data_;
    }
    return data->FlushNow(std::chrono::steady_clock::now() + timeout);
}

bool Runtime::stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!started_ || stopped_) {
            stopped_ = true;
            return flushed_;
        }
        stopped_ = true;
    }
    stop_->RequestStop();
    recorder_->signals().Notify(FlushSignals::kStop);
    // Nothing is lost by cutting a fetch short.
    abort_sync_->store(true);
    if (sync_thread_.joinable()) sync_thread_.join();
    if (cache_) cache_->SaveIfDue(true, NowMs());

    const auto deadline = std::chrono::steady_clock::now() + config_.flush_timeout;
    std::mutex watchdog_mutex;
    std::condition_variable watchdog_cv;
    bool done = false;
    std::thread watchdog([&] {
        std::unique_lock<std::mutex> lock(watchdog_mutex);
        if (!watchdog_cv.wait_until(lock, deadline, [&] { return done; })) abort_delivery_->store(true);
    });
    if (delivery_thread_.joinable()) delivery_thread_.join();
    const bool ok = data_->FlushAll(deadline);
    {
        std::lock_guard<std::mutex> lock(watchdog_mutex);
        done = true;
    }
    watchdog_cv.notify_all();
    watchdog.join();
    health_->SetMode(SyncMode::kIdle);

    if (!ok) {
        const auto [queued_impressions, queued_events] = recorder_->Pending();
        const Unsent unsent = data_->unsent();
        config_.logger.Warning(
            "Flushing queued data on destroy timed out; " + std::to_string(queued_impressions + unsent.impressions) +
            " impressions, " + std::to_string(queued_events + unsent.events) + " events, " +
            std::to_string(unsent.counts) + " counts and " + std::to_string(unsent.unique_keys) + " unique keys" +
            (unsent.init_config ? ", and the init config," : "") + " were not sent");
    }
    std::lock_guard<std::mutex> lock(mutex_);
    flushed_ = ok;
    return ok;
}

}  // namespace split::runtime
