#include "server_side/local_backends.hpp"

#include <mutex>

namespace split::runtime {

namespace {

class LocalFileBackend final : public LocalBackend {
public:
    LocalFileBackend(LocalhostConfig config, EventSink sink, Logger logger, core::ImpressionsMode mode)
        : telemetry_(std::make_shared<TelemetryStorage>()),
          manager_(mode),
          localhost_(std::move(config), std::move(sink), std::move(logger)) {}

    void OnReady(std::function<void()> callback) override { localhost_.OnReady(std::move(callback)); }
    void Start() override { localhost_.Start(); }
    void stop() override { localhost_.stop(); }

    bool IsReady() const override { return localhost_.IsReady(); }
    bool BlockUntilReady(Millis timeout) const override { return localhost_.BlockUntilReady(timeout); }
    Status status() const override { return localhost_.status(); }

    std::shared_ptr<const core::ClientData> data() const override { return localhost_.snapshot(); }
    std::shared_ptr<TelemetryStorage> telemetry() const override { return telemetry_; }

    std::vector<core::Impression> RecordTreatment(Operation operation, std::int64_t latency_ms,
                                                  std::vector<core::DecoratedImpression> impressions) override {
        telemetry_->RecordLatency(operation, latency_ms);
        std::vector<std::pair<core::Impression, bool>> pairs;
        pairs.reserve(impressions.size());
        for (auto& d : impressions) pairs.emplace_back(std::move(d.impression), d.disabled);
        std::lock_guard<std::mutex> lock(mutex_);
        return manager_.Process(std::move(pairs), NowMs()).first.for_listener;
    }

    bool RecordEvent(core::Event, std::int64_t latency_ms) override {
        telemetry_->RecordLatency(Operation::TrackCall(), latency_ms);
        return true;
    }

    void RecordException(Operation operation) override { telemetry_->RecordException(operation); }

    std::vector<std::string> FlagNames() const override { return localhost_.snapshot()->FlagNames(); }

    std::vector<core::Flag> AllFlags() const override {
        const auto snapshot = localhost_.snapshot();
        std::vector<core::Flag> out;
        for (const auto& name : snapshot->FlagNames()) {
            if (const auto* flag = snapshot->flag(name)) out.push_back(*flag);
        }
        return out;
    }

private:
    std::shared_ptr<TelemetryStorage> telemetry_;
    std::mutex mutex_;
    core::ImpressionsManager manager_;
    Localhost localhost_;
};

class SharedStoreBackend final : public LocalBackend {
public:
    SharedStoreBackend(RuntimeConfig config, std::shared_ptr<ConsumerBackend> backend,
                       std::optional<Millis> local_cache_ttl)
        : consumer_(std::move(config), std::move(backend), local_cache_ttl) {}

    void OnReady(std::function<void()> callback) override { consumer_.OnReady(std::move(callback)); }
    void Start() override { consumer_.Start(); }
    void stop() override { consumer_.stop(); }

    bool IsReady() const override { return consumer_.IsReady(); }
    bool BlockUntilReady(Millis timeout) const override { return consumer_.BlockUntilReady(timeout); }
    Status status() const override { return consumer_.status(); }

    std::shared_ptr<const core::ClientData> data() const override { return consumer_.storage().View(); }
    std::shared_ptr<TelemetryStorage> telemetry() const override { return consumer_.recorder()->telemetry(); }

    std::vector<core::Impression> RecordTreatment(Operation operation, std::int64_t latency_ms,
                                                  std::vector<core::DecoratedImpression> impressions) override {
        return consumer_.recorder()->RecordTreatment(operation, latency_ms, std::move(impressions));
    }

    bool RecordEvent(core::Event event, std::int64_t latency_ms) override {
        return consumer_.recorder()->RecordEvent(event, latency_ms);
    }

    void RecordException(Operation operation) override { consumer_.recorder()->RecordException(operation); }

    std::vector<std::string> FlagNames() const override { return consumer_.storage().FlagNames(); }
    std::vector<core::Flag> AllFlags() const override { return consumer_.storage().AllFlags(); }

private:
    Consumer consumer_;
};

}  // namespace

std::unique_ptr<LocalBackend> MakeLocalFileBackend(LocalhostConfig config, EventSink sink, Logger logger,
                                                   core::ImpressionsMode impressions_mode) {
    return std::make_unique<LocalFileBackend>(std::move(config), std::move(sink), std::move(logger),
                                              impressions_mode);
}

std::unique_ptr<LocalBackend> MakeSharedStoreBackend(RuntimeConfig config, std::shared_ptr<ConsumerBackend> backend,
                                                     std::optional<Millis> local_cache_ttl) {
    return std::make_unique<SharedStoreBackend>(std::move(config), std::move(backend), local_cache_ttl);
}

}  // namespace split::runtime
