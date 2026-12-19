#ifndef SPLIT_SDK_INNER_HPP_
#define SPLIT_SDK_INNER_HPP_

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "core/client.hpp"
#include "core/evaluator.hpp"
#include "core/impressions.hpp"
#include "core/validation.hpp"
#include "runtime/config.hpp"
#include "runtime/flavor.hpp"
#include "runtime/fork.hpp"
#include "runtime/local_backend.hpp"
#include "runtime/log_throttle.hpp"
#include "runtime/runtime.hpp"
#include "runtime/telemetry.hpp"
#include "sdk/dispatcher.hpp"
#include "sdk/edition.hpp"
#include "sdk/evaluation_mode.hpp"
#include "sdk/logging.hpp"
#include "sdk/ready_timer.hpp"
#include "sdk/settings.hpp"
#include "split/types.hpp"

namespace split::detail {

// Shared state behind the factory, clients and managers, ported from `inner.rs`: the backend
// for the chosen mode, the recording path, the evaluator and the events thread.

// Live factories per SDK key (Python `_INSTANTIATED_FACTORIES`), ported from `registry.rs`.
// `RegisterFactory` warns about redundant factories and returns (active, redundant).
std::pair<std::size_t, std::size_t> RegisterFactory(const std::string& sdk_key, const runtime::Logger& logger);
void UnregisterFactory(const std::string& sdk_key);
std::size_t ActiveFactories(const std::string& sdk_key);

// Writes validation results: errors as errors, the rest as warnings.
void Emit(const runtime::Logger& logger, const core::Logs& logs);

// `sanitize` from `client/config.py`: the runtime configuration plus the sanitized fallback
// treatments. Warnings go to `logs`.
struct Sanitized {
    runtime::RuntimeConfig runtime;
    core::FallbackTreatmentsConfig fallback;
};
// `device_key` is set for a client-side factory; the edition decides what that means.
Sanitized Sanitize(const Edition& edition, const CommonSettings& config, const ProductConfig& product,
                   const std::string& sdk_key, core::Logs& logs, bool consumer = false,
                   const std::optional<std::string>& device_key = std::nullopt);

// Only the fallback treatments of Sanitize, for a factory that never got as far as a full sanitize.
core::FallbackTreatmentsConfig SanitizeFallbacks(const CommonSettings& config, core::Logs& logs);

// Python-style JSON of public values. Lists become arrays of strings.
core::Json ToJson(const Value& value);
core::Json ToJson(const std::map<std::string, Value>& map);

// HOME, then USERPROFILE, then ".".
std::string HomeDirectory();

class Inner {
public:
    // Validates, builds and starts the SDK. Throws SdkError. `device_key` is the one identity of a
    // client-side factory (with its `bucketing_key`, which is validated like the matching key); nullopt builds
    // the server-side SDK.
    static std::shared_ptr<Inner> Create(const Edition& edition, const std::string& sdk_key,
                                         const CommonSettings& config, const ProductConfig& product,
                                         const std::optional<std::string>& device_key,
                                         const std::optional<std::string>& bucketing_key = std::nullopt);
    // A factory that failed to start, or was refused: it exists so the application can carry on. Every call
    // returns the configured fallback treatment (control when none is configured, or when the configuration
    // itself is what failed), false or nothing, and nothing is recorded or sent. Reports itself destroyed.
    // With `creation_failed`, an ERROR says what the factory does instead (Create has logged why it failed).
    static std::shared_ptr<Inner> CreateNoOp(const CommonSettings& config, bool client_side,
                                             bool creation_failed = false);
    static std::shared_ptr<Inner> CreateNoOp(runtime::Logger logger, core::FallbackTreatmentsConfig fallback,
                                             std::chrono::milliseconds ready_timeout, bool client_side);
    ~Inner();
    Inner(const Inner&) = delete;
    Inner& operator=(const Inner&) = delete;

    bool IsDestroyed() const { return noop_ || destroyed_.load(); }
    // Client-side mode's matching key; nullopt otherwise.
    const std::optional<std::string>& device_key() const noexcept { return device_key_; }
    const std::optional<std::string>& bucketing_key() const noexcept { return bucketing_key_; }
    // The factory started as a no-op; see CreateNoOp.
    bool IsNoOp() const noexcept { return noop_; }
    // For a client-side factory this is the readiness of its first key.
    bool IsReady() const;
    core::SdkState state() const;
    Status status() const;
    // Throws SdkError(kTimeout), after recording the timeout and firing kSdkReadyTimedOut.
    // Throws SdkError: kStart for a factory that could not be created or after fork(), kTimeout when `key` is
    // not ready in time. The overload without a key waits for the factory's first key.
    void BlockUntilReady(std::chrono::milliseconds timeout);
    void BlockUntilReady(const Key& key, std::chrono::milliseconds timeout);
    // The same, for the scope of `key` (client-side) or the factory, without throwing: false on timeout, on a
    // destroyed factory and for a key that is not served.
    bool WaitReady(const Key& key, std::chrono::milliseconds timeout);

    // Client-side factories serve full matching/bucketing identities. AddKey trims and validates the key,
    // starts fetching its memberships in the background and returns true when it is served or already destroyed;
    // false (with the reason logged) for an invalid key, a full registry or a destroyed factory.
    // `normalized_key` receives the trimmed identity used by the returned client.
    bool AddKey(std::string key, std::optional<std::string> bucketing_key = std::nullopt,
                Key* normalized_key = nullptr);
    // The one NoOp factory shared by every client handed out for an invalid key; created on first use.
    std::shared_ptr<Inner> SharedNoOp();
    // Stops serving a key and drops its events and memberships. False for the first key and for a key not served.
    bool RemoveKey(const std::string& key);
    // Marks this full client identity destroyed, releases matching-key membership when its last live client is
    // gone, then flushes the shared recorder. The default client is included; the factory stays operational.
    // False when the identity was unknown or already destroyed.
    bool DestroyKey(const Key& key);
    // Whether evaluations and events for `key` are accepted; server-side factories serve every key.
    bool ServesKey(const std::string& key) const;
    // Flags are ready and the memberships of `key` are loaded (server-side: the factory is ready).
    bool KeyReady(const Key& key) const;
    // Registers a handler for the events of one key's scope (the factory's, outside client-side mode).
    void On(const Key& key, SdkEvent event, EventHandler handler);
    // Idempotent. A second call, from another thread, returns only once the first has finished, so the final
    // flush is done. A call from the events thread, or re-entered from the thread that is destroying, returns
    // at once: it could never be served.
    void Destroy();
    // Sends queued data now (standalone and device modes); see SplitClient::flush.
    bool Flush(std::chrono::milliseconds timeout);
    std::chrono::milliseconds flush_timeout() const noexcept { return flush_timeout_; }
    // The ready timeout in force; zero when the timer is off.
    std::chrono::milliseconds ready_timeout() const noexcept { return ready_timeout_; }
    void SetUserConsent(UserConsent consent);
    // Changes the level of every line this factory writes from now on (Factory::SetLogLevel).
    void SetLogLevel(LogLevel level);
    LogLevel log_level() const;
    UserConsent user_consent() const;

    // Evaluation and tracking, ported from `client.rs`. In client-side mode each key is ready on its own: a key
    // whose memberships are not loaded yet gets control and a "not ready" impression.
    core::EvaluationResult Treatment(core::Method method, const Key& key, const std::string& flag,
                                     const Attributes* attributes, const EvaluationOptions* options);
    core::Treatments treatments(core::Method method, const Key& key, const std::vector<std::string>& targets,
                                bool by_sets, const Attributes* attributes, const EvaluationOptions* options);
    bool Track(const Key& key, const std::string& traffic_type, const std::string& event_type,
               std::optional<double> value, const Properties* properties);
    void On(SdkEvent event, EventHandler handler);

    // The manager, ported from `manager.rs`.
    std::vector<std::string> Names();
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

    // Create without its failure log: builds the factory, logging through `base_logger`.
    static std::shared_ptr<Inner> Start(const Edition& edition, const std::string& sdk_key,
                                        const CommonSettings& config, const ProductConfig& product,
                                        const std::optional<std::string>& device_key,
                                        const std::optional<std::string>& bucketing_key,
                                        StartupContext& startup_context, const runtime::Logger& base_logger);

    // Builds and starts the backend of one mode. Each sets `telemetry_` and connects readiness to the dispatcher.
    void StartFromLocalFile(const Edition& edition, const CommonSettings& config, const ProductConfig& product,
                            runtime::RuntimeConfig rc);
    void StartFromSharedStore(const Edition& edition, const ProductConfig& product, runtime::RuntimeConfig rc);
    void StartFromFmeCloud(runtime::RuntimeConfig rc);
    void StartFrom(RolloutPlanSource source, const Edition& edition, const CommonSettings& config,
                   const ProductConfig& product, runtime::RuntimeConfig rc);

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
    R Evaluate(core::Method method, const Key& key, const Attributes* attributes, Fallback fallback, Run run);
    // Client-side mode: false, with an error logged, for any matching key the factory does not serve.
    bool AcceptsKey(const Key& key, const char* op) const;
    bool ClientDestroyed(const Key& key) const;
    // The waits behind WaitReady: until the memberships of another key are loaded, and until the backend of
    // the factory (or of its first key) is ready.
    bool WaitForKey(const std::string& key, std::chrono::milliseconds timeout);
    bool WaitForBackend(std::chrono::milliseconds timeout);
    // The state evaluations of `key` see: readiness is per key in client-side mode.
    core::SdkState StateFor(const Key& key) const;
    // Client-side readiness, called from sync threads.
    // What kSdkReady and kSdkReadyFromCache carry for `key`'s scope (see EventMetadata).
    EventMetadata ReadyMetadata(const std::string& key) const;
    void OnFlagsReady();
    void OnMembershipsLoaded(const std::string& key);
    void OnKeySegmentsUpdated(const std::string& key);
    // The events scope of a full matching/bucketing identity in client-side mode, "" otherwise.
    std::string ScopeOf(const Key& key) const;
    // The ready timeout (CommonSettings::ready_timeout): starts the timer thread and arms the factory's own scope with
    // the deadline `created + timeout`; ArmReadyTimer arms another scope (see CommonSettings::ready_timeout).
    void StartReadyTimer(std::chrono::milliseconds timeout, std::chrono::steady_clock::time_point created);
    void ArmReadyTimer(const std::string& scope);
    // On the timer thread: fires kSdkReadyTimedOut for `scope` unless it is ready or the factory is destroyed.
    void OnReadyTimeout(const std::string& scope);
    // Whether `scope` reached SDK_READY (not just a cache hit).
    bool ScopeReady(const std::string& scope) const;
    // Flag-set calls evaluate nothing before the key is ready; logs, and says whether this is that case.
    bool FlagSetsNotReady(core::Method method, const Key& key);
    // Writes the logs of an evaluation or a track call; the not-ready warning goes through not_ready_throttle_.
    void EmitCallLogs(const core::Logs& logs);
    // Blocks a second Destroy until the first one is done; see Destroy.
    void WaitDestroyed();

    std::string sdk_key_;
    // Client-side mode's only matching key; fixed for the factory's lifetime.
    std::optional<std::string> device_key_;
    std::optional<std::string> bucketing_key_;
    runtime::Logger logger_;
    // A caller that evaluates in a loop before the SDK is ready would otherwise write one warning per call.
    runtime::LogThrottle not_ready_throttle_{std::chrono::seconds(10)};
    // How treatments are computed; never null. See `EvaluationMode`.
    std::shared_ptr<const core::Evaluator> evaluator_ = MakeEvaluator(EvaluationMode::kLocal, {});
    // The sanitized fallback treatments evaluator_ was built with; a no-op client of this factory reuses them.
    core::FallbackTreatmentsConfig fallback_config_;
    core::ClientOptions options_;
    std::chrono::milliseconds flush_timeout_{5000};
    std::atomic<bool> destroyed_{false};
    // Destroy hand-over: `destroy_done_` once the first Destroy has finished; `destroyer_` is its thread.
    std::mutex destroy_mutex_;
    std::condition_variable destroy_cv_;
    bool destroy_done_ = false;
    std::thread::id destroyer_;
    std::mutex noop_mutex_;
    std::shared_ptr<Inner> shared_noop_;
    std::chrono::milliseconds ready_timeout_{0};
    std::chrono::steady_clock::time_point ready_deadline_;
    bool noop_ = false;
    bool noop_client_side_ = false;
    std::atomic<bool> registered_{false};
    // Client-side mode: which keys are served, from the flavor the runtime uses.
    std::shared_ptr<const runtime::Flavor> flavor_;
    // Client-side readiness. Flags are ready once the first sync completed; a key is ready when, in addition,
    // its memberships came from the service. Guarded by `ready_mutex_`, which also protects the hand-over from
    // either event to the other, so a key is never left waiting for a notification that already went by.
    using ClientIdentity = std::pair<std::string, std::string>;
    std::set<ClientIdentity> clients_;
    std::set<ClientIdentity> destroyed_clients_;
    // True when a client other than `except` still serves `matching_key`. Called with `keys_mutex_` held.
    bool HasOtherLiveClient(const std::string& matching_key, const ClientIdentity& except) const;
    std::set<std::string> destroyed_timeout_scopes_;
    // Serializes AddKey, RemoveKey and the loaded-key hand-over; taken before ready_mutex_.
    mutable std::mutex keys_mutex_;
    mutable std::mutex ready_mutex_;
    std::condition_variable ready_cv_;
    bool flags_ready_ = false;
    std::set<std::string> loaded_keys_;
    // `runtime::ForkGeneration()` when the threads started.
    std::uint64_t fork_generation_ = 0;
    mutable std::atomic<bool> fork_logged_{false};
    std::shared_ptr<runtime::TelemetryStorage> telemetry_;
    // Declared before the backends so it outlives them: their threads feed it.
    std::unique_ptr<Dispatcher> dispatcher_;
    // After the dispatcher, which it feeds, so it stops first. Null when CommonSettings::ready_timeout is not positive.
    std::unique_ptr<ReadyTimer> ready_timer_;
    std::unique_ptr<runtime::Runtime> runtime_;
    // Localhost or consumer mode (server-side only); null in standalone mode.
    std::unique_ptr<runtime::LocalBackend> local_;
};

}  // namespace split::detail

#endif
