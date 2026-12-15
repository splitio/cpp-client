#include "sdk/inner.hpp"

#include <sstream>

#include "core/labels.hpp"
#include "runtime/http.hpp"
#include "runtime/pluggable.hpp"
#ifdef SPLIT_WITH_REDIS
#include "runtime/redis.hpp"
#endif

namespace split::detail {

namespace {

SyncMode ToPublic(runtime::SyncMode mode) {
    switch (mode) {
        case runtime::SyncMode::kPolling: return SyncMode::kPolling;
        case runtime::SyncMode::kStreaming: return SyncMode::kStreaming;
        case runtime::SyncMode::kIdle: break;
    }
    return SyncMode::kIdle;
}

std::string SecondsText(std::chrono::milliseconds timeout) {
    std::ostringstream out;
    out << static_cast<double>(timeout.count()) / 1000.0;
    return out.str();
}

// Where the rollout plan (the flag definitions and targeting rules) comes from. Decided once, from the SDK
// key and the config.
//
// All three sources evaluate locally, in this process, with the same evaluator. They differ only in where
// the rollout plan is read from. Harness's documentation calls this "local evaluation" (as opposed to the
// "remote evaluation" of a thin SDK, which this SDK does not implement; see `EvaluationMode`). The other
// SDKs call the three sources standalone, localhost and consumer mode; the comments give those names.
enum class RolloutPlanSource {
    // Downloaded from the Harness FME cloud over HTTP and kept in memory, with sync and delivery threads.
    // This serves the server-side SDK and, for a `client_side::SplitFactory`, the client-side SDK.
    // ("Standalone mode".)
    kFmeCloud,
    // Read from a local file (JSON, YAML or the legacy `.split` format). Nothing is sent. Chosen by the
    // SDK key "localhost". ("Localhost mode".)
    kLocalFile,
    // Read from a shared store (Redis or a custom `StorageWrapper`) that an external Split Synchronizer
    // fills. The store is read on each call, on the caller's thread. ("Consumer mode".)
    kSharedStore,
};

RolloutPlanSource ChooseRolloutPlanSource(const std::string& sdk_key, const Config& config) {
    if (sdk_key == "localhost") return RolloutPlanSource::kLocalFile;
    return (config.redis || config.storage_wrapper) ? RolloutPlanSource::kSharedStore : RolloutPlanSource::kFmeCloud;
}

// Whether a client-side identity is valid: the matching key and, when there is one, the bucketing key (neither
// may be empty or longer than 250 characters). Keys are not trimmed. Problems go to `logger`.
bool ValidIdentity(const std::string& matching, const std::optional<std::string>& bucketing, const char* op,
                   const runtime::Logger& logger) {
    core::Logs logs;
    const core::Input input = bucketing
                                  ? core::Input::key(core::Input::string(matching), core::Input::string(*bucketing))
                                  : core::Input::string(matching);
    const auto key = core::ValidateKey(logs, input, op);
    Emit(logger, logs);
    return key && key->matching == matching && (!bucketing || key->bucketing == bucketing);
}

// Throws SdkError for an invalid key or for options that cannot be combined. Warnings go to `logger`.
void ValidateConfig(const std::string& sdk_key, const Config& config, const std::optional<std::string>& device_key,
                    const std::optional<std::string>& bucketing_key, RolloutPlanSource source,
                    const runtime::Logger& logger) {
    core::Logs logs;
    const bool valid = core::ValidateFactoryInstantiation(logs, core::Input::string(sdk_key));
    Emit(logger, logs);
    if (!valid) throw SdkError(SdkError::Kind::kInvalidSdkKey, "factory instantiation: you passed an invalid sdk_key");

    if (source == RolloutPlanSource::kSharedStore && config.redis && config.storage_wrapper) {
        throw SdkError(SdkError::Kind::kStorage, "storage: set either Config::redis or Config::storage_wrapper");
    }
    if (!device_key) return;

    if (source == RolloutPlanSource::kLocalFile || config.redis || config.storage_wrapper) {
        throw SdkError(
            SdkError::Kind::kStart,
            "factory instantiation: a client-side factory cannot use the localhost key, redis or storage_wrapper");
    }
    if (!ValidIdentity(*device_key, bucketing_key, "factory instantiation", logger)) {
        throw SdkError(SdkError::Kind::kStart, "factory instantiation: you passed an invalid device_key");
    }
    if (config.device_max_response_bytes == 0) {
        throw SdkError(SdkError::Kind::kStart,
                       "factory instantiation: device_max_response_bytes must be greater than 0");
    }
}

// Called from a catch block: rethrows the current exception as the SdkError kind that describes it.
[[noreturn]] void RethrowAsSdkError() {
    try {
        throw;
    } catch (const SdkError&) {
        throw;
    } catch (const runtime::StoreError& e) {
        throw SdkError(SdkError::Kind::kStorage, std::string("storage: ") + e.what());
    } catch (const runtime::LocalhostError& e) {
        throw SdkError(SdkError::Kind::kLocalhost, std::string("localhost mode: ") + e.what());
    } catch (const std::exception& e) {
        throw SdkError(SdkError::Kind::kStart, std::string("could not start the SDK: ") + e.what());
    }
}

}  // namespace

std::shared_ptr<Inner> Inner::Create(const std::string& sdk_key, const Config& config,
                                     const std::optional<std::string>& device_key,
                                     const std::optional<std::string>& bucketing_key) {
    const auto created = std::chrono::steady_clock::now();
    const runtime::Logger logger = MakeLogger(config.logger);
    const RolloutPlanSource source = ChooseRolloutPlanSource(sdk_key, config);
    ValidateConfig(sdk_key, config, device_key, bucketing_key, source, logger);

    core::Logs logs;
    Sanitized sanitized = Sanitize(config, sdk_key, logs, source == RolloutPlanSource::kSharedStore, device_key);
    Emit(logger, logs);
    runtime::RuntimeConfig& rc = sanitized.runtime;
    rc.logger = logger;

    std::shared_ptr<Inner> inner(new Inner());
    inner->fork_generation_ = runtime::ForkGeneration();
    inner->sdk_key_ = sdk_key;
    inner->device_key_ = device_key;
    if (device_key) inner->flavor_ = rc.flavor;
    inner->logger_ = logger;
    inner->evaluator_ = MakeEvaluator(EvaluationMode::kLocal, std::move(sanitized.fallback));
    inner->options_ = core::ClientOptions{rc.labels_enabled, source == RolloutPlanSource::kLocalFile};
    inner->flush_timeout_ = config.flush_timeout;
    const auto [active, redundant] = RegisterFactory(sdk_key, logger);
    inner->registered_ = true;
    rc.telemetry_init.active_factories = active;
    rc.telemetry_init.redundant_factories = redundant;
    try {
        const auto metadata = runtime::SdkMetadata::FromConfig(rc);
        inner->dispatcher_ = std::make_unique<Dispatcher>(config.impression_listener, metadata.machine_name,
                                                          metadata.sdk_version, rc.impressions_queue_size, logger);
        switch (source) {
            case RolloutPlanSource::kLocalFile: inner->StartFromLocalFile(config, std::move(rc)); break;
            case RolloutPlanSource::kSharedStore: inner->StartFromSharedStore(config, std::move(rc)); break;
            case RolloutPlanSource::kFmeCloud: inner->StartFromFmeCloud(std::move(rc)); break;
        }
        inner->StartReadyTimer(config.ready_timeout, created);
    } catch (const std::exception&) {
        inner->Destroy();
        RethrowAsSdkError();
    }
    return inner;
}

std::shared_ptr<Inner> Inner::CreateNoOp(const Config& config) { return CreateNoOp(MakeLogger(config.logger)); }

std::shared_ptr<Inner> Inner::CreateNoOp(runtime::Logger logger) {
    std::shared_ptr<Inner> inner(new Inner());
    inner->logger_ = std::move(logger);
    inner->noop_ = true;
    inner->destroyed_ = true;
    return inner;
}

void Inner::StartFromLocalFile(const Config& config, runtime::RuntimeConfig rc) {
    runtime::LocalhostConfig lc;
    const std::string home = HomeDirectory();
    lc.split_file = config.split_file.empty() ? home + "/.split" : config.split_file;
    lc.segment_directory = config.segment_directory.empty() ? home : config.segment_directory;
    lc.refresh_enabled = config.localhost_refresh_enabled;
    lc.features_refresh_rate = config.features_refresh_rate.value_or(lc.features_refresh_rate);
    lc.segments_refresh_rate = config.segments_refresh_rate.value_or(lc.segments_refresh_rate);
    lc.flag_sets_filter = rc.flag_sets_filter;
    telemetry_ = std::make_shared<runtime::TelemetryStorage>();
    local_manager_.emplace(rc.impressions_mode);
    localhost_ = std::make_unique<runtime::Localhost>(std::move(lc), dispatcher_->Sink(), logger_);
    localhost_->OnReady(dispatcher_->ReadyNotifier([this] { return ReadyMetadata(""); }));
    localhost_->Start();
}

void Inner::StartFromSharedStore(const Config& config, runtime::RuntimeConfig rc) {
    std::shared_ptr<runtime::ConsumerBackend> backend;
    std::optional<std::chrono::milliseconds> cache;
    if (config.storage_wrapper) {
        backend = std::make_shared<runtime::PluggableBackend>(config.storage_wrapper, config.storage_prefix, logger_);
    } else {
#ifdef SPLIT_WITH_REDIS
        backend = std::make_shared<runtime::RedisBackend>(*config.redis, logger_);
        if (config.redis_local_cache_enabled) cache = config.redis_local_cache_ttl;
#else
        throw SdkError(SdkError::Kind::kStorage, "storage: this SDK was built without Redis (SPLIT_REDIS=OFF)");
#endif
    }
    consumer_ = std::make_unique<runtime::Consumer>(std::move(rc), std::move(backend), cache);
    telemetry_ = consumer_->recorder()->telemetry();
    consumer_->OnReady(dispatcher_->ReadyNotifier([this] { return ReadyMetadata(""); }));
    consumer_->Start();
}

void Inner::StartFromFmeCloud(runtime::RuntimeConfig rc) {
    runtime_ = std::make_unique<runtime::Runtime>(std::move(rc), dispatcher_->Sink());
    telemetry_ = runtime_->telemetry();
    if (device_key_) {
        // Readiness and updates are per key: each key has its own events scope.
        dispatcher_->AddScope(*device_key_);
        runtime_->OnReady([this] { OnFlagsReady(); });
        runtime_->OnMembershipsLoaded([this](const std::string& key) { OnMembershipsLoaded(key); });
        runtime_->OnKeySegmentsUpdated(dispatcher_->KeySink());
        // The cache holds the first key only.
        runtime_->OnReadyFromCache([this] {
            dispatcher_->Notify(core::SdkInternalEvent::kSdkReadyFromCache, *device_key_, ReadyMetadata(*device_key_));
        });
    } else {
        runtime_->OnReady(dispatcher_->ReadyNotifier([this] { return ReadyMetadata(""); }));
        runtime_->OnReadyFromCache(dispatcher_->ReadyFromCacheNotifier([this] { return ReadyMetadata(""); }));
    }
    runtime_->Start();
}

Inner::~Inner() {
    // The threads this would join belong to the parent process.
    if (Forked()) {
        AbandonBackends();
        return;
    }
    if (!IsDestroyed()) Destroy();
}

bool Inner::ForkedCall(const char* op) const {
    if (!Forked()) return false;
    if (!fork_logged_.exchange(true)) {
        logger_.Error(std::string(op) +
                      ": this factory was created before the process called fork(), so its background threads do "
                      "not exist in this child process and it cannot work here. Create a new factory in the child "
                      "after fork(). Calls on this one return control, and nothing is recorded or sent.");
    }
    return true;
}

void Inner::AbandonBackends() noexcept {
    // Their destructors would join threads that exist only in the parent, or wait on their locks.
    runtime::AbandonAfterFork(ready_timer_.release());
    runtime::AbandonAfterFork(dispatcher_.release());
    runtime::AbandonAfterFork(runtime_.release());
    runtime::AbandonAfterFork(localhost_.release());
    runtime::AbandonAfterFork(consumer_.release());
    // This factory is not live in the child, and the child's registry no longer counts it.
    registered_ = false;
}

bool Inner::IsReady() const {
    if (Forked()) return false;
    if (runtime_) return runtime_->IsReady();
    if (consumer_) return consumer_->IsReady();
    return localhost_ && localhost_->IsReady();
}

core::SdkState Inner::state() const {
    if (IsDestroyed()) return core::SdkState::kDestroyed;
    if (Forked()) return core::SdkState::kNotReady;
    // Definitions loaded from the persisted cache are good enough to evaluate with.
    if (IsReady() || (runtime_ && runtime_->ReadyFromCache())) return core::SdkState::kReady;
    return core::SdkState::kNotReady;
}

Status Inner::status() const {
    if (Forked()) return Status{};
    runtime::Status s;
    if (runtime_) s = runtime_->status();
    if (localhost_) s = localhost_->status();
    if (consumer_) s = consumer_->status();
    Status out;
    out.ready = s.ready;
    out.ready_from_cache = runtime_ && runtime_->ReadyFromCache();
    out.mode = ToPublic(s.mode);
    if (auto it = s.last_successful_sync.find(runtime::Resource::kFlags); it != s.last_successful_sync.end()) {
        out.last_flags_sync_ms = it->second;
    }
    if (auto it = s.last_successful_sync.find(runtime::Resource::kSegments); it != s.last_successful_sync.end()) {
        out.last_segments_sync_ms = it->second;
    }
    return out;
}

void Inner::BlockUntilReady(std::chrono::milliseconds timeout) {
    if (noop_) {
        throw SdkError(SdkError::Kind::kStart, "SDK Initialization: the factory could not be created");
    }
    if (ForkedCall("block_until_ready")) {
        throw SdkError(SdkError::Kind::kStart,
                       "SDK Initialization: this factory was created before fork(); create a new factory in the child "
                       "process");
    }
    if (WaitReady(device_key_.value_or(""), timeout)) return;
    throw SdkError(SdkError::Kind::kTimeout, "SDK Initialization: time of " + SecondsText(timeout) + " exceeded");
}

bool Inner::WaitReady(const std::string& key, std::chrono::milliseconds timeout) {
    if (noop_ || IsDestroyed() || Forked()) return false;
    const bool another_key = runtime_ && device_key_ && key != *device_key_;
    if (another_key && !flavor_->Serves(key)) return false;
    const bool ready = another_key ? WaitForKey(key, timeout) : WaitForBackend(timeout);
    if (ready) return true;
    if (IsDestroyed()) return false;
    telemetry_->RecordBurTimeout();
    dispatcher_->Notify(core::SdkInternalEvent::kSdkReadyTimedOut, ScopeOf(key));
    return false;
}

bool Inner::WaitForKey(const std::string& key, std::chrono::milliseconds timeout) {
    std::unique_lock<std::mutex> lock(ready_mutex_);
    const bool done = ready_cv_.wait_for(
        lock, timeout, [&] { return IsDestroyed() || (flags_ready_ && loaded_keys_.count(key) > 0); });
    return done && !IsDestroyed();
}

bool Inner::WaitForBackend(std::chrono::milliseconds timeout) {
    if (runtime_) return runtime_->BlockUntilReady(timeout);
    if (localhost_) return localhost_->BlockUntilReady(timeout);
    if (consumer_) return consumer_->BlockUntilReady(timeout);
    return false;
}

std::string Inner::ScopeOf(const std::string& key) const { return device_key_ ? key : std::string(); }

EventMetadata Inner::ReadyMetadata(const std::string& key) const {
    EventMetadata metadata;
    // Localhost and consumer modes: nothing is fetched from Harness by this process, so it is not an initial load.
    if (localhost_ || consumer_) return metadata;
    // Only the first key of a client-side factory is persisted.
    std::optional<std::int64_t> saved;
    if (runtime_ && (!device_key_ || key == *device_key_)) saved = runtime_->CacheSavedMs();
    metadata.initial_cache_load = !saved;
    metadata.last_update_timestamp = saved;
    return metadata;
}

void Inner::OnFlagsReady() {
    std::vector<std::string> keys;
    {
        std::lock_guard<std::mutex> lock(ready_mutex_);
        flags_ready_ = true;
        // The first key's memberships are part of the first sync.
        loaded_keys_.insert(*device_key_);
        keys.assign(loaded_keys_.begin(), loaded_keys_.end());
    }
    ready_cv_.notify_all();
    for (const auto& key : keys) dispatcher_->Notify(core::SdkInternalEvent::kSdkReady, key, ReadyMetadata(key));
}

void Inner::OnMembershipsLoaded(const std::string& key) {
    bool ready = false;
    {
        std::lock_guard<std::mutex> lock(ready_mutex_);
        loaded_keys_.insert(key);
        ready = flags_ready_;
    }
    ready_cv_.notify_all();
    if (ready) dispatcher_->Notify(core::SdkInternalEvent::kSdkReady, key, ReadyMetadata(key));
}

std::shared_ptr<Inner> Inner::SharedNoOp() {
    std::lock_guard<std::mutex> lock(noop_mutex_);
    if (!shared_noop_) shared_noop_ = CreateNoOp(logger_);
    return shared_noop_;
}

bool Inner::AddKey(const std::string& key, const std::optional<std::string>& bucketing_key) {
    if (noop_ || !device_key_ || !runtime_ || IsDestroyed()) return false;
    if (ForkedCall("client")) return false;
    if (!ValidIdentity(key, bucketing_key, "client", logger_)) {
        logger_.Error("client: the key is invalid; no client was created for it");
        return false;
    }
    if (flavor_->Serves(key)) return true;
    // The scope goes first so the events of the key's memberships find it.
    dispatcher_->AddScope(key);
    if (runtime_->AddKey(key)) {
        ArmReadyTimer(key);
        return true;
    }
    if (flavor_->Serves(key)) return true;
    dispatcher_->RemoveScope(key);
    logger_.Error("client: this factory already serves " + std::to_string(runtime::KeyRegistry::kMaxKeys) +
                  " keys; destroy a client you no longer need first");
    return false;
}

bool Inner::RemoveKey(const std::string& key) {
    if (noop_ || !device_key_ || !runtime_ || IsDestroyed() || Forked()) return false;
    if (key == *device_key_ || !runtime_->RemoveKey(key)) return false;
    {
        std::lock_guard<std::mutex> lock(ready_mutex_);
        loaded_keys_.erase(key);
    }
    if (ready_timer_) ready_timer_->Cancel(key);
    dispatcher_->RemoveScope(key);
    return true;
}

bool Inner::DestroyKey(const std::string& key) {
    if (noop_ || !device_key_ || IsDestroyed() || Forked() || key == *device_key_ || !ServesKey(key)) return false;
    Flush(flush_timeout_);
    return RemoveKey(key);
}

void Inner::StartReadyTimer(std::chrono::milliseconds timeout, std::chrono::steady_clock::time_point created) {
    if (timeout <= std::chrono::milliseconds::zero()) return;
    ready_timeout_ = timeout;
    ready_deadline_ = created + timeout;
    ready_timer_ = std::make_unique<ReadyTimer>([this](const std::string& scope) { OnReadyTimeout(scope); });
    ArmReadyTimer(device_key_.value_or(""));
}

void Inner::ArmReadyTimer(const std::string& scope) {
    if (!ready_timer_) return;
    const auto now = std::chrono::steady_clock::now();
    // The factory's deadline while it lies ahead, otherwise a full window of its own.
    ready_timer_->Arm(scope, ready_deadline_ > now ? ready_deadline_ : now + ready_timeout_);
}

bool Inner::ScopeReady(const std::string& scope) const {
    if (!device_key_) return IsReady();
    std::lock_guard<std::mutex> lock(ready_mutex_);
    return flags_ready_ && loaded_keys_.count(scope) > 0;
}

void Inner::OnReadyTimeout(const std::string& scope) {
    if (IsDestroyed() || Forked() || ScopeReady(scope)) return;
    logger_.Warning("Ready timeout reached (" + SecondsText(ready_timeout_) +
                    " s): the SDK is not ready yet; it keeps trying in the background");
    dispatcher_->Notify(core::SdkInternalEvent::kSdkReadyTimedOut, scope);
}

bool Inner::ServesKey(const std::string& key) const {
    if (noop_) return false;
    return !flavor_ || flavor_->Serves(key);
}

bool Inner::KeyReady(const std::string& key) const {
    if (!device_key_ || !runtime_ || noop_) return StateFor(key) == core::SdkState::kReady;
    if (IsDestroyed() || Forked()) return false;
    // SDK_READY semantics: the flags are synchronized and the key's memberships are loaded. Definitions served
    // from the cache do not count, so this agrees with WaitUntilReady and the factory-wide IsReady.
    return runtime_->IsReady() && (key == *device_key_ || runtime_->snapshot()->MembershipsLoaded(key));
}

core::SdkState Inner::StateFor(const std::string& key) const {
    if (!device_key_ || !runtime_ || noop_) return state();
    if (IsDestroyed()) return core::SdkState::kDestroyed;
    if (Forked()) return core::SdkState::kNotReady;
    if (KeyReady(key)) return core::SdkState::kReady;
    // The cache holds the first key's definitions and memberships; they are good enough to evaluate with.
    return key == *device_key_ && !runtime_->IsReady() && runtime_->ReadyFromCache() ? core::SdkState::kReady
                                                                                     : core::SdkState::kNotReady;
}

void Inner::WaitDestroyed() {
    if (dispatcher_ && dispatcher_->OnDispatcherThread()) return;
    std::unique_lock<std::mutex> lock(destroy_mutex_);
    if (destroyer_ == std::this_thread::get_id()) return;
    destroy_cv_.wait(lock, [this] { return destroy_done_; });
}

void Inner::Destroy() {
    if (noop_) return;
    if (destroyed_.exchange(true)) {
        logger_.Info("Factory already destroyed.");
        WaitDestroyed();
        return;
    }
    {
        std::lock_guard<std::mutex> lock(destroy_mutex_);
        destroyer_ = std::this_thread::get_id();
    }
    // Releases the callers waiting in WaitDestroyed however this returns.
    struct Done {
        Inner& self;
        ~Done() {
            {
                std::lock_guard<std::mutex> lock(self.destroy_mutex_);
                self.destroy_done_ = true;
            }
            self.destroy_cv_.notify_all();
        }
    } done{*this};
    if (Forked()) {
        logger_.Info("Factory destroy called after fork(): its threads belong to the parent process, nothing to stop.");
        AbandonBackends();
        return;
    }
    const auto deadline = std::chrono::steady_clock::now() + flush_timeout_;
    logger_.Info("Factory destroy called, stopping tasks.");
    {
        // Wakes the callers waiting for a key to become ready.
        std::lock_guard<std::mutex> lock(ready_mutex_);
    }
    ready_cv_.notify_all();
    if (ready_timer_) ready_timer_->Stop();
    if (runtime_) runtime_->stop();
    if (localhost_) localhost_->stop();
    if (consumer_) consumer_->stop();
    if (dispatcher_) dispatcher_->Stop(deadline);
    if (registered_.exchange(false)) UnregisterFactory(sdk_key_);
}

bool Inner::Flush(std::chrono::milliseconds timeout) {
    if (IsDestroyed() || ForkedCall("flush")) return false;
    if (runtime_) {
        if (runtime_->recorder()->consent() != runtime::Consent::kGranted) {
            const auto [impressions, events] = runtime_->recorder()->Pending();
            return impressions + events == 0;
        }
        return runtime_->Flush(timeout);
    }
    return true;
}

void Inner::SetUserConsent(UserConsent consent) {
    if (noop_ || ForkedCall("set_user_consent")) return;
    if (!runtime_) {
        logger_.Warning("set_user_consent: user consent only applies to standalone and device modes; ignored");
        return;
    }
    if (consent == UserConsent::kUnknown && runtime_->recorder()->consent() != runtime::Consent::kUnknown) {
        logger_.Warning(
            "set_user_consent: the consent status cannot go back to UNKNOWN once it is GRANTED or DECLINED; "
            "ignored");
        return;
    }
    const auto mapped = consent == UserConsent::kGranted    ? runtime::Consent::kGranted
                        : consent == UserConsent::kDeclined ? runtime::Consent::kDeclined
                                                            : runtime::Consent::kUnknown;
    runtime_->recorder()->set_consent(mapped);
}

UserConsent Inner::user_consent() const {
    if (!runtime_ || Forked()) return UserConsent::kGranted;
    switch (runtime_->recorder()->consent()) {
        case runtime::Consent::kDeclined: return UserConsent::kDeclined;
        case runtime::Consent::kUnknown: return UserConsent::kUnknown;
        case runtime::Consent::kGranted: break;
    }
    return UserConsent::kGranted;
}

void Inner::On(SdkEvent event, EventHandler handler) { On(device_key_.value_or(""), event, std::move(handler)); }

void Inner::On(const std::string& key, SdkEvent event, EventHandler handler) {
    if (noop_ || ForkedCall("on")) return;
    dispatcher_->RegisterHandler(ScopeOf(key), event, std::move(handler));
}

std::shared_ptr<const core::ClientData> Inner::data() const {
    if (consumer_) return consumer_->storage().View();
    if (runtime_) return runtime_->snapshot();
    return localhost_->snapshot();
}

std::vector<core::Impression> Inner::RecordTreatment(runtime::Operation op, std::int64_t latency_ms,
                                                     std::vector<core::DecoratedImpression> impressions) {
    if (runtime_) return runtime_->recorder()->RecordTreatment(op, latency_ms, std::move(impressions));
    if (consumer_) return consumer_->recorder()->RecordTreatment(op, latency_ms, std::move(impressions));
    telemetry_->RecordLatency(op, latency_ms);
    std::vector<std::pair<core::Impression, bool>> pairs;
    pairs.reserve(impressions.size());
    for (auto& d : impressions) pairs.emplace_back(std::move(d.impression), d.disabled);
    std::lock_guard<std::mutex> lock(local_mutex_);
    return local_manager_->Process(std::move(pairs), runtime::NowMs()).first.for_listener;
}

bool Inner::RecordEvent(core::Event event, std::int64_t latency_ms) {
    if (runtime_) return runtime_->recorder()->RecordEvent(std::move(event), latency_ms);
    if (consumer_) return consumer_->recorder()->RecordEvent(event, latency_ms);
    telemetry_->RecordLatency(runtime::Operation::TrackCall(), latency_ms);
    return true;
}

core::EvaluationResult Inner::ExceptionResult(std::string_view flag) const {
    return evaluator_->ControlResult(flag, std::string(core::labels::kException), core::EvaluationError::kException);
}

namespace {

std::int64_t ElapsedMs(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
}

core::Input KeyInput(const Key& key) {
    if (!key.bucketing_key) return core::Input::string(key.matching_key);
    return core::Input::key(core::Input::string(key.matching_key), core::Input::string(*key.bucketing_key));
}

core::Input AttributesInput(const Attributes* attributes) {
    return attributes ? core::Input::FromJson(ToJson(*attributes)) : core::Input::Null();
}

std::optional<core::Input> PropertiesInput(const EvaluationOptions* options) {
    if (!options || !options->properties) return std::nullopt;
    return core::Input::FromJson(ToJson(*options->properties));
}

core::Input NamesInput(const std::vector<std::string>& names) {
    std::vector<core::Input> items;
    items.reserve(names.size());
    for (const auto& n : names) items.push_back(core::Input::string(n));
    return core::Input::List(std::move(items));
}

}  // namespace

template <typename R, typename Run, typename Fallback>
R Inner::Evaluate(core::Method method, const std::string& key, const Attributes* attributes, Fallback fallback,
                  Run run) {
    if (ForkedCall(core::MethodName(method))) return fallback();
    const core::SdkState st = StateFor(key);
    if (st == core::SdkState::kNotReady) telemetry_->RecordNotReadyUsage();
    const auto start = std::chrono::steady_clock::now();
    const auto op = runtime::Operation::Eval(method);
    try {
        const auto snap = data();
        const core::Client client(st, *snap, *evaluator_, options_, runtime::NowMs());
        auto outcome = run(client);
        Emit(logger_, outcome.logs);
        if (!outcome.impressions.empty()) {
            auto for_listener = RecordTreatment(op, ElapsedMs(start), std::move(outcome.impressions));
            dispatcher_->impressions(std::move(for_listener), attributes);
        }
        return std::move(outcome.result);
    } catch (const std::exception& e) {
        logger_.Error(std::string(core::MethodName(method)) + ": an exception occurred while evaluating: " + e.what());
    } catch (...) {
        logger_.Error(std::string(core::MethodName(method)) +
                      ": an unknown exception occurred while evaluating");
    }
    RecordException(op);
    return fallback();
}

bool Inner::AcceptsKey(const std::string& matching_key, const char* op) const {
    if (!device_key_ || flavor_->Serves(matching_key)) return true;
    logger_.Error(std::string(op) +
                  ": this factory does not serve that key (ask for factory.client(key) first); nothing is evaluated "
                  "or recorded");
    return false;
}

core::EvaluationResult Inner::Treatment(core::Method method, const Key& key, const std::string& flag,
                                        const Attributes* attributes, const EvaluationOptions* options) {
    if (noop_) return evaluator_->ControlResult(flag, std::nullopt, core::EvaluationError::kNotReady);
    if (!AcceptsKey(key.matching_key, core::MethodName(method))) {
        return evaluator_->ControlResult(flag, std::nullopt, core::EvaluationError::kInvalidInput);
    }
    return Evaluate<core::EvaluationResult>(
        method, key.matching_key, attributes, [&] { return ExceptionResult(flag); },
        [&](const core::Client& c) {
            const auto props = PropertiesInput(options);
            return c.GetTreatmentDetails(method, KeyInput(key), core::Input::string(flag), AttributesInput(attributes),
                                         props ? &*props : nullptr);
        });
}

// Nothing resolves a flag set before the key is ready (Dart `treatmentsByFlagSets`): the answer is an empty map
// and no impression is recorded, unlike a single flag or a list, which answer control and record "not ready".
bool Inner::FlagSetsNotReady(core::Method method, const std::string& key) {
    if (Forked() || StateFor(key) != core::SdkState::kNotReady) return false;
    telemetry_->RecordNotReadyUsage();
    logger_.Warning(std::string(core::MethodName(method)) +
                    ": The SDK is not ready, results may be incorrect. Make sure to wait for SDK readiness before "
                    "using this method; no treatments are returned and no impressions are recorded");
    return true;
}

core::Treatments Inner::treatments(core::Method method, const Key& key, const std::vector<std::string>& targets,
                                   bool by_sets, const Attributes* attributes, const EvaluationOptions* options) {
    // `error` is why the call did not evaluate; none means an exception while evaluating.
    const auto controls = [&](std::optional<core::EvaluationError> error) {
        core::Treatments out;
        if (by_sets) return out;
        for (auto& name : core::ControlTreatmentNames(NamesInput(targets))) {
            auto r = error ? evaluator_->ControlResult(name, std::nullopt, *error) : ExceptionResult(name);
            out.emplace_back(std::move(name), core::TreatmentWithConfig{std::move(r.treatment), std::move(r.config)});
        }
        return out;
    };
    if (noop_) return controls(core::EvaluationError::kNotReady);
    if (!AcceptsKey(key.matching_key, core::MethodName(method))) return controls(core::EvaluationError::kInvalidInput);
    if (by_sets && FlagSetsNotReady(method, key.matching_key)) return {};
    const auto fallback = [&] { return controls(std::nullopt); };
    return Evaluate<core::Treatments>(method, key.matching_key, attributes, fallback, [&](const core::Client& c) {
        const auto props = PropertiesInput(options);
        const auto* p = props ? &*props : nullptr;
        if (by_sets) {
            return c.GetTreatmentsByFlagSets(method, KeyInput(key), NamesInput(targets), AttributesInput(attributes),
                                             p);
        }
        return c.GetTreatments(method, KeyInput(key), NamesInput(targets), AttributesInput(attributes), p);
    });
}

bool Inner::Track(const std::string& key, const std::string& traffic_type, const std::string& event_type,
                  std::optional<double> value, const Properties* properties) {
    if (noop_ || !AcceptsKey(key, "track")) return false;
    if (ForkedCall("track")) return false;
    const core::SdkState st = StateFor(key);
    if (st == core::SdkState::kNotReady) telemetry_->RecordNotReadyUsage();
    const auto start = std::chrono::steady_clock::now();
    try {
        const auto snap = data();
        const core::Client client(st, *snap, *evaluator_, options_, runtime::NowMs());
        auto outcome =
            client.Track(core::Input::string(key), core::Input::string(traffic_type), core::Input::string(event_type),
                         value ? core::Input::Floating(*value) : core::Input::Null(),
                         properties ? core::Input::FromJson(ToJson(*properties)) : core::Input::Null());
        Emit(logger_, outcome.logs);
        return outcome.result && RecordEvent(std::move(*outcome.result), ElapsedMs(start));
    } catch (const std::exception& e) {
        logger_.Error(std::string("track: an exception occurred: ") + e.what());
    } catch (...) {
        logger_.Error("track: an unknown exception occurred");
    }
    RecordException(runtime::Operation::TrackCall());
    return false;
}

namespace {

constexpr const char* kManagerDestroyed = "Client has already been destroyed - no calls possible.";

SplitView ToView(const core::Flag& flag) {
    SplitView view;
    view.name = flag.name;
    view.traffic_type = flag.traffic_type_name;
    view.killed = flag.killed;
    std::set<std::string> treatments;
    for (const auto& c : flag.conditions) {
        for (const auto& p : c.partitions) treatments.insert(p.treatment);
    }
    view.treatments.assign(treatments.begin(), treatments.end());
    view.change_number = flag.change_number;
    for (const auto& [t, c] : flag.configurations) {
        if (c) view.configs.emplace(t, *c);
    }
    view.default_treatment = flag.default_treatment;
    const std::set<std::string> sets(flag.sets.begin(), flag.sets.end());
    view.sets.assign(sets.begin(), sets.end());
    view.impressions_disabled = flag.impressions_disabled;
    for (const auto& p : flag.prerequisites) view.prerequisites.push_back(Prerequisite{p.flag, p.treatments});
    return view;
}

}  // namespace

bool Inner::ManagerUsable(const char* op) {
    if (ForkedCall(op)) return false;
    switch (state()) {
        case core::SdkState::kDestroyed: logger_.Error(kManagerDestroyed); return false;
        case core::SdkState::kNotReady:
            telemetry_->RecordNotReadyUsage();
            logger_.Warning(std::string(op) +
                            ": The SDK is not ready, results may be incorrect. Make sure to wait for SDK readiness "
                            "before using this method");
            return true;
        case core::SdkState::kReady: break;
    }
    return true;
}

void Inner::RecordException(runtime::Operation op) {
    if (consumer_) {
        consumer_->recorder()->RecordException(op);
    } else {
        telemetry_->RecordException(op);
    }
}

std::vector<std::string> Inner::SplitNames() {
    if (!ManagerUsable("split_names")) return {};
    if (!consumer_) return (runtime_ ? runtime_->snapshot() : localhost_->snapshot())->FlagNames();
    try {
        return consumer_->storage().FlagNames();
    } catch (const runtime::StoreError& e) {
        logger_.Error(std::string("Error reading feature flag names from storage: ") + e.what());
        return {};
    }
}

std::vector<SplitView> Inner::Splits() {
    if (!ManagerUsable("splits")) return {};
    std::vector<SplitView> out;
    if (consumer_) {
        try {
            for (const auto& flag : consumer_->storage().AllFlags()) out.push_back(ToView(flag));
        } catch (const runtime::StoreError& e) {
            logger_.Error(std::string("Error reading feature flags from storage: ") + e.what());
        }
        return out;
    }
    const auto snap = runtime_ ? runtime_->snapshot() : localhost_->snapshot();
    for (const auto& name : snap->FlagNames()) {
        if (const auto* flag = snap->flag(name)) out.push_back(ToView(*flag));
    }
    return out;
}

std::optional<SplitView> Inner::Split(const std::string& name) {
    if (noop_ || ForkedCall("split")) return std::nullopt;
    const core::SdkState st = state();
    if (st == core::SdkState::kNotReady) telemetry_->RecordNotReadyUsage();
    const auto snap = data();
    const core::Client client(st, *snap, *evaluator_, options_, runtime::NowMs());
    const auto outcome = client.ManagerSplit(core::Input::string(name));
    Emit(logger_, outcome.logs);
    if (!outcome.result) return std::nullopt;
    return ToView(*outcome.result);
}

}  // namespace split::detail
