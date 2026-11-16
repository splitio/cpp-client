#include "server_side/configs_runtime.hpp"

#include <algorithm>
#include <chrono>

#include "core/error.hpp"
#include "runtime/api.hpp"
#include "runtime/senders.hpp"

namespace split::runtime {

namespace {

constexpr std::size_t kMaxPagesPerSync = 1000;
constexpr Millis kMaxRetryDelay{60'000};
constexpr const char* kImpressionsPath = "testImpressions/bulk";

bool Success(long status) { return status >= 200 && status < 300; }

RuntimeConfig Prepared(RuntimeConfig config, const ConfigsRuntimeOptions& options) {
    config.urls.sdk = options.configs_url;
    config.urls.events = options.events_url;
    return config;
}

Headers RequestHeaders(const RuntimeConfig& config) {
    const SdkMetadata metadata = SdkMetadata::FromConfig(config);
    Headers headers = metadata.headers();
    // The Configs SDKs name the SDK version this way; the shared HTTP client also sends
    // `SplitSDKVersion`.
    headers.emplace_back("X-Harness-FME-SDK-Version", metadata.sdk_version);
    return headers;
}

}  // namespace

ConfigsRuntime::ConfigsRuntime(RuntimeConfig base, ConfigsRuntimeOptions options)
    : config_(Prepared(std::move(base), options)),
      options_(std::move(options)),
      http_(config_),
      headers_(RequestHeaders(config_)),
      stop_(std::make_shared<StopSignal>()) {
    UsePositiveRate(options_.poll_interval, ConfigsRuntimeOptions{}.poll_interval, "pollingInterval", config_.logger);
    UsePositiveRate(options_.impressions_interval, ConfigsRuntimeOptions{}.impressions_interval,
                    "impressionsPushInterval", config_.logger);
    health_.SetMode(SyncMode::kPolling);
    sync_thread_ = std::thread([this] { SyncLoop(); });
    try {
        push_thread_ = std::thread([this] { PushLoop(); });
    } catch (...) {
        stop_->RequestStop();
        sync_thread_.join();
        throw;
    }
}

ConfigsRuntime::~ConfigsRuntime() { stop(); }

void ConfigsRuntime::stop() {
    if (stopped_.exchange(true)) return;
    stop_->RequestStop();
    if (sync_thread_.joinable()) sync_thread_.join();
    if (push_thread_.joinable()) push_thread_.join();
    if (!Flush(options_.flush_timeout)) {
        config_.logger.Warning("configs: some impressions could not be sent before stopping");
    }
    health_.SetMode(SyncMode::kIdle);
}

void ConfigsRuntime::SyncLoop() {
    Millis retry{1000};
    while (!stop_->StopRequested()) {
        const bool ok = SyncOnce();
        Millis wait = options_.poll_interval;
        if (ok) {
            if (!health_.IsReady()) health_.SetReady();
            retry = Millis{1000};
        } else {
            // Until the first success, try again soon; after that keep the poll interval.
            if (!health_.IsReady() && config_.retry_enabled) wait = std::min(retry, options_.poll_interval);
            retry = std::min(retry * 2, kMaxRetryDelay);
        }
        if (stop_->WaitFor(wait)) return;
    }
}

bool ConfigsRuntime::SyncOnce() {
    try {
        std::int64_t since = storage_.snapshot()->flag_change_number();
        for (std::size_t page = 0; page < kMaxPagesPerSync; ++page) {
            const HttpResponse response = http_.Get(config_.urls.sdk, "v1/configs",
                                                    {{"since", std::to_string(since)}, {"rbSince", "-1"}}, headers_);
            if (!Success(response.status)) throw ApiError(response.status, "could not fetch configs");
            const core::configs::Changes changes = core::configs::ParseChanges(response.body);
            Apply(changes);
            if (changes.till == since) break;
            since = changes.till;
        }
        health_.RecordSuccess(Resource::kFlags);
        return true;
    } catch (const ApiError& e) {
        config_.logger.Error(std::string("configs: error fetching configs: ") + e.what());
    } catch (const HttpError& e) {
        config_.logger.Error(std::string("configs: error fetching configs: ") + e.what());
    } catch (const core::ParseError& e) {
        config_.logger.Error(std::string("configs: the configs response is not valid: ") + e.what());
    } catch (const std::exception& e) {
        config_.logger.Error(std::string("configs: unexpected error while synchronizing: ") + e.what());
    }
    return false;
}

void ConfigsRuntime::Apply(const core::configs::Changes& changes) {
    std::vector<core::Flag> flags;
    for (const auto& config : changes.updated) {
        try {
            flags.push_back(core::configs::ToFlag(config));
        } catch (const core::ParseError& e) {
            // One bad config must not hold back the others.
            config_.logger.Warning(std::string("configs: skipping a config that cannot be used: ") + e.what());
            continue;
        }
        if (flags.back().unsupported_matcher) {
            config_.logger.Warning("configs: " + flags.back().name +
                                   " uses a targeting rule this SDK does not support (such as segments); it evaluates "
                                   "to control");
        }
    }
    for (const auto& name : changes.removed) flags.push_back(core::configs::RemovedFlag(name, changes.till));
    storage_.UpdateFlags(std::move(flags), changes.till, false);
}

void ConfigsRuntime::Record(std::vector<core::Impression> impressions) {
    std::lock_guard<std::mutex> lock(queue_mutex_);
    for (auto& impression : impressions) {
        if (queue_.size() >= options_.impressions_queue_size) {
            if (dropped_++ == 0) config_.logger.Warning("configs: the impressions queue is full; dropping impressions");
            continue;
        }
        queue_.push_back(std::move(impression));
    }
    if (queue_.size() < options_.impressions_queue_size) dropped_ = 0;
}

std::vector<core::Impression> ConfigsRuntime::TakeBatch() {
    std::lock_guard<std::mutex> lock(queue_mutex_);
    const std::size_t count = std::min(queue_.size(), std::max<std::size_t>(options_.impressions_bulk_size, 1));
    std::vector<core::Impression> batch(std::make_move_iterator(queue_.begin()),
                                        std::make_move_iterator(queue_.begin() + static_cast<std::ptrdiff_t>(count)));
    queue_.erase(queue_.begin(), queue_.begin() + static_cast<std::ptrdiff_t>(count));
    return batch;
}

void ConfigsRuntime::Requeue(std::vector<core::Impression> batch) {
    std::lock_guard<std::mutex> lock(queue_mutex_);
    // Keep the original order, and the queue bounded: what no longer fits is dropped.
    const std::size_t room =
        options_.impressions_queue_size > queue_.size() ? options_.impressions_queue_size - queue_.size() : 0;
    if (batch.size() > room) batch.resize(room);
    queue_.insert(queue_.begin(), std::make_move_iterator(batch.begin()), std::make_move_iterator(batch.end()));
}

bool ConfigsRuntime::PushBatch() {
    std::lock_guard<std::mutex> send(send_mutex_);
    std::vector<core::Impression> batch = TakeBatch();
    if (batch.empty()) return true;
    try {
        Headers headers = headers_;
        headers.emplace_back("SplitSDKImpressionsMode", "DEBUG");
        const HttpResponse response =
            http_.Post(config_.urls.events, kImpressionsPath,
                       ImpressionsBulk(batch).dump(-1, ' ', false, core::Json::error_handler_t::replace), headers);
        if (Success(response.status)) return true;
        config_.logger.Error("configs: error sending impressions: HTTP " + std::to_string(response.status));
    } catch (const std::exception& e) {
        config_.logger.Error(std::string("configs: error sending impressions: ") + e.what());
    }
    Requeue(std::move(batch));
    return false;
}

void ConfigsRuntime::PushLoop() {
    while (!stop_->WaitFor(options_.impressions_interval)) {
        while (PushBatch()) {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            if (queue_.empty()) break;
        }
    }
}

bool ConfigsRuntime::Flush(Millis timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for (;;) {
        {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            if (queue_.empty()) return true;
        }
        if (std::chrono::steady_clock::now() >= deadline || !PushBatch()) break;
    }
    std::lock_guard<std::mutex> lock(queue_mutex_);
    return queue_.empty();
}

}  // namespace split::runtime
