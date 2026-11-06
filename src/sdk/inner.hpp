#ifndef SPLIT_SDK_INNER_HPP_
#define SPLIT_SDK_INNER_HPP_

#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "core/client.hpp"
#include "core/evaluator.hpp"
#include "core/impressions.hpp"
#include "core/validation.hpp"
#include "runtime/config.hpp"
#include "runtime/consumer.hpp"
#include "runtime/fork.hpp"
#include "runtime/localhost.hpp"
#include "runtime/runtime.hpp"
#include "runtime/telemetry.hpp"
#include "sdk/dispatcher.hpp"
#include "sdk/evaluation_mode.hpp"
#include "split/config.hpp"
#include "split/types.hpp"

namespace split::detail {

// Shared state behind the factory, clients and managers, ported from `inner.rs`: the backend
// for the chosen mode, the recording path, the evaluator and the events thread.

// Live factories per SDK key (Python `_INSTANTIATED_FACTORIES`), ported from `registry.rs`.
// `RegisterFactory` warns about redundant factories and returns (active, redundant).
std::pair<std::size_t, std::size_t> RegisterFactory(const std::string& sdk_key, const runtime::Logger& logger);
void UnregisterFactory(const std::string& sdk_key);
std::size_t ActiveFactories(const std::string& sdk_key);

// The caller's logger, or warnings and errors to stderr.
runtime::Logger MakeLogger(const split::Logger& logger);
void Emit(const runtime::Logger& logger, const core::Logs& logs);

// `sanitize` from `client/config.py`: the runtime configuration plus the sanitized fallback
// treatments. Warnings go to `logs`.
struct Sanitized {
    runtime::RuntimeConfig runtime;
    core::FallbackTreatmentsConfig fallback;
};
// `device_key` is set for a client-side factory and selects the client-side flavor.
Sanitized Sanitize(const Config& config, const std::string& sdk_key, core::Logs& logs, bool consumer = false,
                   const std::optional<std::string>& device_key = std::nullopt);

// Python-style JSON of public values. Lists become arrays of strings.
core::Json ToJson(const Value& value);
core::Json ToJson(const std::map<std::string, Value>& map);

// HOME, then USERPROFILE, then ".".
std::string HomeDirectory();

class Inner {
public:
    // Validates, builds and starts the SDK. Throws SdkError. `device_key` is the one identity of a
    // client-side factory; nullopt builds the server-side SDK.
    static std::shared_ptr<Inner> Create(const std::string& sdk_key, const Config& config,
                                         const std::optional<std::string>& device_key);
    ~Inner();
    Inner(const Inner&) = delete;
    Inner& operator=(const Inner&) = delete;

    bool IsDestroyed() const { return destroyed_.load(); }
    // Client-side mode's matching key; nullopt otherwise.
    const std::optional<std::string>& device_key() const noexcept { return device_key_; }
    bool IsReady() const;
    core::SdkState state() const;
    Status status() const;
    void BlockUntilReady(std::chrono::milliseconds timeout);
    void Destroy();
    // Sends queued data now (standalone and device modes); see SplitClient::flush.
    bool Flush(std::chrono::milliseconds timeout);
    void SetUserConsent(UserConsent consent);
    UserConsent user_consent() const;

    // Evaluation and tracking, ported from `client.rs`.
    core::EvaluationResult Treatment(core::Method method, const Key& key, const std::string& flag,
                                     const Attributes* attributes, const EvaluationOptions* options);
    core::Treatments treatments(core::Method method, const Key& key, const std::vector<std::string>& targets,
                                bool by_sets, const Attributes* attributes, const EvaluationOptions* options);
    bool Track(const std::string& key, const std::string& traffic_type, const std::string& event_type,
               std::optional<double> value, const Properties* properties);
    void On(SdkEvent event, EventHandler handler);

    // The manager, ported from `manager.rs`.
    std::vector<std::string> SplitNames();
    std::vector<SplitView> Splits();
    std::optional<SplitView> Split(const std::string& name);

    runtime::TelemetryStorage& telemetry() const { return *telemetry_; }
    Dispatcher& dispatcher() const { return *dispatcher_; }
    const runtime::Logger& logger() const { return logger_; }

    // True in a process that was forked after this factory started its threads: they exist only in
    // the parent, so every call returns without touching them or their locks. See runtime/fork.hpp.
    bool Forked() const noexcept { return runtime::ForkGeneration() != fork_generation_; }

private:
    Inner() = default;

    // Builds and starts the backend of one mode. Each sets `telemetry_` and connects readiness to the dispatcher.
    void StartFromLocalFile(const Config& config, runtime::RuntimeConfig rc);
    void StartFromSharedStore(const Config& config, runtime::RuntimeConfig rc);
    void StartFromFmeCloud(runtime::RuntimeConfig rc);

    // The definitions for one call: a snapshot in memory, a store view in consumer mode.
    std::shared_ptr<const core::ClientData> data() const;
    void RecordException(runtime::Operation op);
    std::vector<core::Impression> RecordTreatment(runtime::Operation op, std::int64_t latency_ms,
                                                  std::vector<core::DecoratedImpression> impressions);
    bool RecordEvent(core::Event event, std::int64_t latency_ms);
    core::EvaluationResult ExceptionResult(std::string_view flag) const;
    bool ManagerUsable(const char* op);
    // `Forked()`, and when it is, logs once that this factory cannot work in this process.
    bool ForkedCall(const char* op) const;
    // Gives up the threads and state of a factory inherited through a fork without destroying them.
    void AbandonBackends() noexcept;

    template <typename R, typename Run, typename Fallback>
    R Evaluate(core::Method method, const Attributes* attributes, Fallback fallback, Run run);
    // Client-side mode: false, with an error logged, for any matching key but the device key.
    bool AcceptsKey(const std::string& matching_key, const char* op) const;

    std::string sdk_key_;
    // Client-side mode's only matching key; fixed for the factory's lifetime.
    std::optional<std::string> device_key_;
    runtime::Logger logger_;
    // How treatments are computed; never null. See `EvaluationMode`.
    std::shared_ptr<const core::Evaluator> evaluator_ = MakeEvaluator(EvaluationMode::kLocal, {});
    core::ClientOptions options_;
    std::chrono::milliseconds flush_timeout_{5000};
    std::atomic<bool> destroyed_{false};
    std::atomic<bool> registered_{false};
    // `runtime::ForkGeneration()` when the threads started.
    std::uint64_t fork_generation_ = 0;
    mutable std::atomic<bool> fork_logged_{false};
    std::shared_ptr<runtime::TelemetryStorage> telemetry_;
    // Declared before the backends so it outlives them: their threads feed it.
    std::unique_ptr<Dispatcher> dispatcher_;
    std::unique_ptr<runtime::Runtime> runtime_;
    std::unique_ptr<runtime::Localhost> localhost_;
    std::unique_ptr<runtime::Consumer> consumer_;
    // Localhost: impressions only reach the listener; nothing is stored or sent.
    std::mutex local_mutex_;
    std::optional<core::ImpressionsManager> local_manager_;
};

}  // namespace split::detail

#endif
