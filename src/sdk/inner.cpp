#include "sdk/inner.hpp"

#include <sstream>

#include "core/labels.hpp"
#include "runtime/environment.hpp"
#include "runtime/http.hpp"
#include "runtime/test_hooks.hpp"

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

const char* SourceName(RolloutPlanSource source) {
    switch (source) {
        case RolloutPlanSource::kFmeCloud: return "standalone";
        case RolloutPlanSource::kLocalFile: return "localhost";
        case RolloutPlanSource::kSharedStore: break;
    }
    return "consumer";
}

Key MakeKey(std::string matching, const std::optional<std::string>& bucketing) {
    Key key(std::move(matching));
    key.bucketing_key = bucketing;
    return key;
}

std::pair<std::string, std::string> ClientId(const Key& key) {
    return {key.matching_key, key.bucketing_key.value_or(key.matching_key)};
}

std::string ClientScope(const Key& key) {
    const auto id = ClientId(key);
    std::string scope = id.first;
    scope.push_back('\0');
    return scope + id.second;
}

std::string MatchingFromScope(const std::string& scope) { return scope.substr(0, scope.find('\0')); }

// The normalized key, or nullopt; what the check found goes to `logs`.
std::optional<Key> ValidatedIdentity(const std::string& matching, const std::optional<std::string>& bucketing,
                                     const char* op, core::Logs& logs) {
    const core::Input input = bucketing
                                  ? core::Input::key(core::Input::string(matching), core::Input::string(*bucketing))
                                  : core::Input::string(matching);
    const auto key = core::ValidateKey(logs, input, op, core::AttributeRules::kBrowser);
    if (!key) return std::nullopt;
    return MakeKey(key->matching, key->bucketing);
}

// Writes the warnings of a factory-argument check, and throws SdkError with its first error, or with `fallback` when
// the check failed without one. The error is not logged here: Inner::Create logs the failure once, with this text.
void EmitOrThrow(const runtime::Logger& logger, const core::Logs& logs, bool valid, SdkError::Kind kind,
                 const char* fallback) {
    core::Logs warnings;
    std::optional<std::string> error;
    for (const auto& entry : logs) {
        if (entry.level != core::LogLevel::kError) {
            warnings.push_back(entry);
        } else if (!error) {
            error = entry.message;
        }
    }
    Emit(logger, warnings);
    if (!valid) throw SdkError(kind, error.value_or(fallback));
}

// Throws SdkError for an invalid SDK key. Warnings go to `logger`.
void ValidateSdkKey(const std::string& sdk_key, const runtime::Logger& logger) {
    core::Logs logs;
    const bool valid = core::ValidateFactoryInstantiation(logs, core::Input::string(sdk_key));
    EmitOrThrow(logger, logs, valid, SdkError::Kind::kInvalidSdkKey,
                "factory instantiation: you passed an invalid sdk_key");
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

struct FactoryIdentity {
    std::optional<std::string> device;
    std::optional<std::string> bucketing;
};

FactoryIdentity NormalizeFactoryIdentity(const Edition& edition, const ProductConfig& product, RolloutPlanSource source,
                                         const std::optional<std::string>& device_key,
                                         const std::optional<std::string>& bucketing_key,
                                         const runtime::Logger& logger) {
    FactoryIdentity normalized{device_key, bucketing_key};
    if (device_key) {
        core::Logs logs;
        const auto key = ValidatedIdentity(*device_key, bucketing_key, "factory instantiation", logs);
        EmitOrThrow(logger, logs, key.has_value(), SdkError::Kind::kStart,
                    "factory instantiation: you passed an invalid device_key");
        normalized.device = key->matching_key;
        normalized.bucketing = key->bucketing_key;
    }
    edition.Validate(product, source, normalized.device, normalized.bucketing, logger);
    return normalized;
}

}  // namespace

namespace {

// Writes the configuration of a new factory at INFO, or keeps it for the startup context when INFO is off.
void ReportConfiguration(const runtime::Logger& logger, StartupContext& startup_context, RolloutPlanSource source,
                         const runtime::RuntimeConfig& rc) {
    const std::string configuration =
        std::string("Creating factory (") + SourceName(source) + " mode): " + runtime::DescribeConfig(rc);
    if (logger.Enabled(runtime::LogLevel::kInfo)) {
        logger.Info(configuration);
        logger.Info("Environment: " + runtime::DescribeEnvironment());
    } else {
        startup_context.SetConfiguration(configuration);
    }
}

}  // namespace

std::optional<Key> NormalizedIdentity(const std::string& matching, const std::optional<std::string>& bucketing,
                                      const char* op, const runtime::Logger& logger) {
    core::Logs logs;
    auto key = ValidatedIdentity(matching, bucketing, op, logs);
    Emit(logger, logs);
    return key;
}

void Inner::StartFrom(RolloutPlanSource source, const Edition& edition, const CommonSettings& config,
                      const ProductConfig& product, runtime::RuntimeConfig rc) {
    switch (source) {
        case RolloutPlanSource::kLocalFile: StartFromLocalFile(edition, config, product, std::move(rc)); break;
        case RolloutPlanSource::kSharedStore: StartFromSharedStore(edition, product, std::move(rc)); break;
        case RolloutPlanSource::kFmeCloud: StartFromFmeCloud(std::move(rc)); break;
    }
}

std::shared_ptr<Inner> Inner::Create(const Edition& edition, const std::string& sdk_key, const CommonSettings& config,
                                     const ProductConfig& product, const std::optional<std::string>& device_key,
                                     const std::optional<std::string>& bucketing_key) {
    const auto startup_context = std::make_shared<StartupContext>();
    const runtime::Logger base_logger = MakeLogger(config, startup_context);
    // The one record of a failed creation, whichever entry point the application used (the constructor, TryCreate or
    // Create, whose no-op factory then says only what it does instead).
    try {
        return Start(edition, sdk_key, config, product, device_key, bucketing_key, *startup_context, base_logger);
    } catch (const std::exception& e) {
        base_logger.Error("factory", std::string("Factory creation failed: ") + e.what());
        throw;
    } catch (...) {
        base_logger.Error("factory", "Factory creation failed with an unknown exception.");
        throw;
    }
}

std::shared_ptr<Inner> Inner::Start(const Edition& edition, const std::string& sdk_key, const CommonSettings& config,
                                    const ProductConfig& product, const std::optional<std::string>& device_key,
                                    const std::optional<std::string>& bucketing_key, StartupContext& startup_context,
                                    const runtime::Logger& base_logger) {
    const auto created = std::chrono::steady_clock::now();
    const runtime::Logger logger = base_logger.WithComponent("factory");
    ValidateSdkKey(sdk_key, logger);
    const RolloutPlanSource source = edition.ChooseSource(sdk_key, product);
    const auto identity = NormalizeFactoryIdentity(edition, product, source, device_key, bucketing_key, logger);
    const auto& normalized_device = identity.device;
    const auto& normalized_bucketing = identity.bucketing;

    core::Logs logs;
    Sanitized sanitized =
        Sanitize(edition, config, product, sdk_key, logs, source == RolloutPlanSource::kSharedStore, normalized_device);
    Emit(logger, logs);
    runtime::RuntimeConfig& rc = sanitized.runtime;
    rc.logger = base_logger.WithComponent("sync");
    ReportConfiguration(logger, startup_context, source, rc);

    std::shared_ptr<Inner> inner(new Inner());
    inner->fork_generation_ = runtime::ForkGeneration();
    inner->sdk_key_ = sdk_key;
    inner->device_key_ = normalized_device;
    inner->bucketing_key_ = normalized_bucketing;
    if (normalized_device) inner->flavor_ = rc.flavor;
    inner->logger_ = base_logger.WithComponent("client");
    inner->fallback_config_ = sanitized.fallback;
    inner->evaluator_ = MakeEvaluator(EvaluationMode::kLocal, std::move(sanitized.fallback));
    inner->options_ =
        core::ClientOptions{rc.labels_enabled, source == RolloutPlanSource::kLocalFile, rc.flavor->attribute_rules(),
                            std::make_shared<const std::vector<std::string>>(rc.flag_sets_filter)};
    inner->flush_timeout_ = runtime::ClampDuration(config.flush_timeout);
    const auto [active, redundant] = RegisterFactory(sdk_key, logger);
    inner->registered_ = true;
    rc.telemetry_init.active_factories = active;
    rc.telemetry_init.redundant_factories = redundant;
    try {
        const auto metadata = runtime::SdkMetadata::FromConfig(rc);
        inner->dispatcher_ = std::make_unique<Dispatcher>(config.impression_listener, metadata.machine_name,
                                                          metadata.sdk_version, rc.impressions_queue_size, base_logger);
        if (normalized_device) {
            inner->clients_.insert(ClientId(MakeKey(*normalized_device, normalized_bucketing)));
        }
        inner->StartFrom(source, edition, config, product, std::move(rc));
        inner->StartReadyTimer(config.ready_timeout, created);
    } catch (...) {
        inner->Destroy();
        RethrowAsSdkError();
    }
    return inner;
}

std::shared_ptr<Inner> Inner::CreateNoOp(const CommonSettings& config, bool client_side, bool creation_failed) {
    const runtime::Logger base_logger = MakeLogger(config, std::make_shared<StartupContext>());
    if (creation_failed) {  // Create logged why; this says what the application gets instead
        base_logger.Error("factory",
                          "This factory does nothing because its creation failed (see the error above): every "
                          "evaluation returns the fallback treatment (or control) and nothing is sent.");
    }
    core::FallbackTreatmentsConfig fallback;
    try {
        // Warnings are dropped: the failed Create already reported what it could.
        core::Logs logs;
        fallback = SanitizeFallbacks(config, logs);
    } catch (const std::exception& e) {
        fallback = {};  // the configuration is what failed: answer control
        base_logger.Warning("factory", std::string("The fallback treatments could not be used (") + e.what() +
                                           "); this factory answers control.");
    } catch (...) {
        fallback = {};
        base_logger.Warning("factory", "The fallback treatments could not be used; this factory answers control.");
    }
    return CreateNoOp(base_logger.WithComponent("client"), std::move(fallback), config.ready_timeout, client_side);
}

std::shared_ptr<Inner> Inner::CreateNoOp(runtime::Logger logger, core::FallbackTreatmentsConfig fallback,
                                         std::chrono::milliseconds ready_timeout, bool client_side) {
    std::shared_ptr<Inner> inner(new Inner());
    inner->logger_ = std::move(logger);
    inner->fallback_config_ = fallback;
    inner->evaluator_ = MakeEvaluator(EvaluationMode::kLocal, std::move(fallback));
    inner->noop_ = true;
    inner->noop_client_side_ = client_side;
    // Names the part that failed in the log, with the reason when the exception carries one.
    const char* component = "event dispatcher";
    std::optional<std::string> reason;
    try {
        if (client_side) {
            inner->dispatcher_ = std::make_unique<Dispatcher>(nullptr, "", "", 1, inner->logger_);
            component = "readiness timeout";
            inner->StartReadyTimer(ready_timeout, std::chrono::steady_clock::now());
        }
    } catch (const std::exception& e) {
        reason = e.what();
    } catch (...) {
        reason = "unknown error";
    }
    if (reason) {
        inner->logger_.Error(std::string("Could not start the NoOp ") + component + " (" + *reason +
                             "); the client remains inert");
        if (inner->ready_timer_) {
            try {
                inner->ready_timer_->Stop();
            } catch (...) {
            }
        }
        if (inner->dispatcher_) {
            try {
                inner->dispatcher_->Stop(std::chrono::steady_clock::now());
            } catch (...) {
            }
        }
        inner->ready_timer_.reset();
        inner->dispatcher_.reset();
    }
    return inner;
}

void Inner::StartFromLocalFile(const Edition& edition, const CommonSettings& config, const ProductConfig& product,
                               runtime::RuntimeConfig rc) {
    local_ = edition.MakeLocalFile(config, product, rc, dispatcher_->Sink(), logger_);
    telemetry_ = local_->telemetry();
    local_->OnReady(dispatcher_->ReadyNotifier([this] { return ReadyMetadata(""); }));
    local_->Start();
}

void Inner::StartFromSharedStore(const Edition& edition, const ProductConfig& product, runtime::RuntimeConfig rc) {
    local_ = edition.MakeSharedStore(product, std::move(rc), logger_);
    telemetry_ = local_->telemetry();
    local_->OnReady(dispatcher_->ReadyNotifier([this] { return ReadyMetadata(""); }));
    local_->Start();
}

void Inner::StartFromFmeCloud(runtime::RuntimeConfig rc) {
    runtime_ = std::make_unique<runtime::Runtime>(std::move(rc), dispatcher_->Sink());
    telemetry_ = runtime_->telemetry();
    if (device_key_) {
        // Readiness and updates are per key: each key has its own events scope.
        const Key first = MakeKey(*device_key_, bucketing_key_);
        dispatcher_->AddScope(ScopeOf(first));
        runtime_->OnReady([this] { OnFlagsReady(); });
        runtime_->OnMembershipsLoaded([this](const std::string& key) { OnMembershipsLoaded(key); });
        runtime_->OnKeySegmentsUpdated(
            [this](const std::string& key, const runtime::NameSet&) { OnKeySegmentsUpdated(key); });
        // The cache holds the first key only.
        runtime_->OnReadyFromCache([this, first] {
            dispatcher_->Notify(core::SdkInternalEvent::kSdkReadyFromCache, ScopeOf(first),
                                ReadyMetadata(first.matching_key));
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
    runtime::AbandonAfterFork(local_.release());
    // This factory is not live in the child, and the child's registry no longer counts it.
    registered_ = false;
}

bool Inner::IsReady() const {
    if (Forked()) return false;
    if (runtime_) return runtime_->IsReady();
    return local_ && local_->IsReady();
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
    if (local_) s = local_->status();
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
    BlockUntilReady(device_key_ ? MakeKey(*device_key_, bucketing_key_) : Key(""), timeout);
}

void Inner::BlockUntilReady(const Key& key, std::chrono::milliseconds timeout) {
    if (noop_) {
        throw SdkError(SdkError::Kind::kStart, "SDK Initialization: the factory could not be created");
    }
    if (ForkedCall("block_until_ready")) {
        throw SdkError(SdkError::Kind::kStart,
                       "SDK Initialization: this factory was created before fork(); create a new factory in the child "
                       "process");
    }
    if (WaitReady(key, timeout)) return;
    // Not a timeout: nothing could become ready any more.
    if (IsDestroyed() || ClientDestroyed(key)) {
        throw SdkError(SdkError::Kind::kStart, "SDK Initialization: the client was destroyed");
    }
    if (device_key_ && key.matching_key != *device_key_ && !ServesKey(key.matching_key)) {
        throw SdkError(SdkError::Kind::kStart, "SDK Initialization: this key is not served any more");
    }
    throw SdkError(SdkError::Kind::kTimeout, "SDK Initialization: time of " + SecondsText(timeout) + " exceeded");
}

bool Inner::WaitReady(const Key& key, std::chrono::milliseconds timeout) {
    timeout = runtime::ClampDuration(timeout);
    if (noop_ || IsDestroyed() || ClientDestroyed(key) || Forked()) return false;
    const bool another_key =
        runtime_ && device_key_ && ClientId(key) != ClientId(MakeKey(*device_key_, bucketing_key_));
    if (another_key && !ServesKey(key.matching_key)) return false;
    const bool ready = another_key ? WaitForKey(key.matching_key, timeout) : WaitForBackend(timeout);
    if (ready) return true;
    if (IsDestroyed() || ClientDestroyed(key)) return false;
    logger_.Warning("factory", "Waiting for the SDK to be ready timed out after " + SecondsText(timeout) +
                                   " s; it keeps trying in the background, and evaluations return the fallback "
                                   "treatment (or control) until it is ready. The WARN and ERROR lines above give "
                                   "the cause.");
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
    if (local_) return local_->BlockUntilReady(timeout);
    return false;
}

std::string Inner::ScopeOf(const Key& key) const { return device_key_ ? ClientScope(key) : std::string(); }

EventMetadata Inner::ReadyMetadata(const std::string& key) const {
    EventMetadata metadata;
    // Localhost and consumer modes: nothing is fetched from Harness by this process, so it is not an initial load.
    if (local_) return metadata;
    // Only the first key of a client-side factory is persisted.
    std::optional<std::int64_t> saved;
    if (runtime_ && (!device_key_ || key == *device_key_)) saved = runtime_->CacheSavedMs();
    metadata.initial_cache_load = !saved;
    metadata.last_update_timestamp = saved;
    return metadata;
}

void Inner::OnFlagsReady() {
    std::vector<std::pair<std::string, std::string>> scopes;
    {
        std::lock_guard<std::mutex> key_lock(keys_mutex_);
        std::lock_guard<std::mutex> lock(ready_mutex_);
        flags_ready_ = true;
        // The first key's memberships are part of the first sync, unless its client was destroyed (and the key
        // retired) first: a key that comes back later counts as loaded only once its own load finishes.
        if (ServesKey(*device_key_) && runtime_->snapshot()->MembershipsLoaded(*device_key_)) {
            loaded_keys_.insert(*device_key_);
        }
        for (const auto& id : clients_) {
            if (loaded_keys_.count(id.first) > 0 && destroyed_clients_.count(id) == 0) {
                scopes.emplace_back(ClientScope(Key(id.first, id.second)), id.first);
            }
        }
    }
    ready_cv_.notify_all();
    for (const auto& [scope, key] : scopes) {
        dispatcher_->Notify(core::SdkInternalEvent::kSdkReady, scope, ReadyMetadata(key));
    }
}

void Inner::OnMembershipsLoaded(const std::string& key) {
    std::vector<std::string> scopes;
    {
        // A load that finishes after its key was removed (or removed and added again) is stale: the key counts
        // as loaded only while it is served and its memberships are stored, which is what KeyReady reads.
        std::lock_guard<std::mutex> key_lock(keys_mutex_);
        if (!ServesKey(key) || !runtime_ || !runtime_->snapshot()->MembershipsLoaded(key)) return;
        std::lock_guard<std::mutex> lock(ready_mutex_);
        loaded_keys_.insert(key);
        if (flags_ready_) {
            for (const auto& id : clients_) {
                if (id.first == key && destroyed_clients_.count(id) == 0) {
                    scopes.push_back(ClientScope(Key(id.first, id.second)));
                }
            }
        }
    }
    ready_cv_.notify_all();
    for (const auto& scope : scopes) {
        dispatcher_->Notify(core::SdkInternalEvent::kSdkReady, scope, ReadyMetadata(key));
    }
}

void Inner::OnKeySegmentsUpdated(const std::string& key) {
    std::vector<std::string> scopes;
    {
        std::lock_guard<std::mutex> lock(keys_mutex_);
        for (const auto& id : clients_) {
            if (id.first == key && destroyed_clients_.count(id) == 0) {
                scopes.push_back(ClientScope(Key(id.first, id.second)));
            }
        }
    }
    for (const auto& scope : scopes) {
        dispatcher_->Notify(core::SdkInternalEvent::kSegmentsUpdated, scope,
                            EventMetadata{EventMetadata::Type::kSegmentsUpdate, {}});
    }
}

std::shared_ptr<Inner> Inner::SharedNoOp() {
    std::lock_guard<std::mutex> lock(noop_mutex_);
    if (!shared_noop_) {
        shared_noop_ =
            CreateNoOp(logger_, fallback_config_, IsDestroyed() ? std::chrono::milliseconds{0} : ready_timeout_, true);
    }
    return shared_noop_;
}

bool Inner::AddKey(std::string key, std::optional<std::string> bucketing_key, Key* normalized_key) {
    if (noop_ || !device_key_ || !runtime_ || IsDestroyed()) return false;
    if (ForkedCall("client")) return false;
    const auto normalized = NormalizedIdentity(key, bucketing_key, "client", logger_);
    if (!normalized) {
        logger_.Error("client: the key is invalid; no client was created for it");
        return false;
    }
    if (normalized_key) *normalized_key = *normalized;
    key = normalized->matching_key;
    bucketing_key = normalized->bucketing_key;
    const auto id = ClientId(*normalized);
    const std::string scope = ClientScope(*normalized);
    // One key operation at a time (never held while waiting or calling user code), so a key being added and
    // removed together cannot be left half-served.
    std::lock_guard<std::mutex> key_lock(keys_mutex_);
    if (destroyed_clients_.count(id) > 0 || clients_.count(id) > 0) return true;
    clients_.insert(id);
    // The scope goes first so the events of the key's memberships find it.
    dispatcher_->AddScope(scope);
    if (flavor_->Serves(key)) {
        // Another identity (another bucketing key) already loads this matching key. This identity still gets its
        // own SDK_READY, or its own SDK_READY_TIMED_OUT when the key is not loaded in time, as every client does in
        // the Dart SDK.
        if (runtime_->IsReady() && runtime_->snapshot()->MembershipsLoaded(key)) {
            dispatcher_->Notify(core::SdkInternalEvent::kSdkReady, scope, ReadyMetadata(key));
        } else {
            ArmReadyTimer(scope);
        }
        return true;
    }
    if (runtime_->AddKey(key)) {
        runtime::KeyRegisteredHook::Run(key);
        ArmReadyTimer(scope);
        // The key is customer data: the line gives the count only.
        logger_.Debug("client", "Client created for a new key; loading its segment memberships (" +
                                    std::to_string(clients_.size()) + " clients).");
        return true;
    }
    clients_.erase(id);
    dispatcher_->RemoveScope(scope);
    // A thread that could not be started is already logged where it failed; only the stopping case is logged here.
    if (!runtime_->IsRunning()) logger_.Error("client: the key could not be added: the factory is stopping");
    return false;
}

bool Inner::RemoveKey(const std::string& key) {
    if (noop_ || !device_key_ || !runtime_ || IsDestroyed() || Forked()) return false;
    if (key == *device_key_) return false;
    std::lock_guard<std::mutex> key_lock(keys_mutex_);
    if (!runtime_->RemoveKey(key)) return false;
    {
        std::lock_guard<std::mutex> lock(ready_mutex_);
        loaded_keys_.erase(key);
    }
    for (auto it = clients_.begin(); it != clients_.end();) {
        if (it->first != key) {
            ++it;
            continue;
        }
        const std::string scope = ClientScope(Key(it->first, it->second));
        if (ready_timer_) ready_timer_->Cancel(scope);
        dispatcher_->RemoveScope(scope);
        destroyed_clients_.erase(*it);
        destroyed_timeout_scopes_.erase(scope);
        it = clients_.erase(it);
    }
    logger_.Debug("client", "Key removed (" + std::to_string(clients_.size()) + " clients).");
    return true;
}

bool Inner::HasOtherLiveClient(const std::string& matching_key, const ClientIdentity& except) const {
    for (const auto& other : clients_) {
        if (other.first == matching_key && other != except && destroyed_clients_.count(other) == 0) return true;
    }
    return false;
}

bool Inner::DestroyKey(const Key& key) {
    if (noop_ || !device_key_ || IsDestroyed() || Forked()) return false;
    const auto id = ClientId(key);
    const std::string scope = ClientScope(key);
    {
        std::lock_guard<std::mutex> key_lock(keys_mutex_);
        if (clients_.count(id) == 0 || destroyed_clients_.count(id) > 0) return false;
        destroyed_clients_.insert(id);
        if (ready_timer_) ready_timer_->Cancel(scope);
        dispatcher_->RemoveScope(scope);
        if (!HasOtherLiveClient(key.matching_key, id) && runtime_ && runtime_->RetireKey(key.matching_key)) {
            std::lock_guard<std::mutex> lock(ready_mutex_);
            loaded_keys_.erase(key.matching_key);
        }
        const std::size_t left =
            clients_.size() > destroyed_clients_.size() ? clients_.size() - destroyed_clients_.size() : 0;
        logger_.Debug("client", "Client destroyed (" + std::to_string(left) +
                                    " clients left); flushing its impressions and events.");
    }
    Flush(flush_timeout_);
    return true;
}

void Inner::StartReadyTimer(std::chrono::milliseconds timeout, std::chrono::steady_clock::time_point created) {
    if (timeout <= std::chrono::milliseconds::zero()) return;
    timeout = runtime::ClampDuration(timeout);
    ready_timeout_ = timeout;
    ready_deadline_ = created + timeout;
    ready_timer_ = std::make_unique<ReadyTimer>([this](const std::string& scope) { OnReadyTimeout(scope); });
    ArmReadyTimer(device_key_ ? ScopeOf(MakeKey(*device_key_, bucketing_key_)) : std::string());
}

void Inner::ArmReadyTimer(const std::string& scope) {
    if (!ready_timer_) return;
    const auto now = std::chrono::steady_clock::now();
    // The factory's deadline while it lies ahead, otherwise a full window of its own.
    ready_timer_->Arm(scope, ready_deadline_ > now ? ready_deadline_ : now + ready_timeout_);
}

bool Inner::ScopeReady(const std::string& scope) const {
    if (!device_key_) return IsReady();
    const std::string key = MatchingFromScope(scope);
    std::lock_guard<std::mutex> lock(ready_mutex_);
    return flags_ready_ && loaded_keys_.count(key) > 0;
}

void Inner::OnReadyTimeout(const std::string& scope) {
    if ((IsDestroyed() && !noop_) || Forked() || ScopeReady(scope)) return;
    if (!noop_) {
        logger_.Warning("factory", "Ready timeout reached (" + SecondsText(ready_timeout_) +
                                       " s): the SDK is not ready yet; it keeps trying in the background. Check the "
                                       "SDK key and network access to the Harness FME endpoints; the WARN and ERROR "
                                       "lines above give the cause.");
    }
    dispatcher_->Notify(core::SdkInternalEvent::kSdkReadyTimedOut, scope);
}

bool Inner::ServesKey(const std::string& key) const {
    if (noop_) return false;
    return !flavor_ || flavor_->Serves(key);
}

bool Inner::ClientDestroyed(const Key& key) const {
    if (!device_key_) return false;
    std::lock_guard<std::mutex> lock(keys_mutex_);
    return destroyed_clients_.count(ClientId(key)) > 0;
}

bool Inner::KeyReady(const Key& key) const {
    if (!device_key_ || !runtime_ || noop_) return StateFor(key) == core::SdkState::kReady;
    if (IsDestroyed() || ClientDestroyed(key) || Forked()) return false;
    // SDK_READY semantics: the flags are synchronized and the key's memberships are loaded. Definitions served
    // from the cache do not count, so this agrees with BlockUntilReady and the factory-wide IsReady.
    const bool another_key = ClientId(key) != ClientId(MakeKey(*device_key_, bucketing_key_));
    return runtime_->IsReady() && (!another_key || runtime_->snapshot()->MembershipsLoaded(key.matching_key));
}

core::SdkState Inner::StateFor(const Key& key) const {
    if (!device_key_ || !runtime_ || noop_) return state();
    if (IsDestroyed() || ClientDestroyed(key)) return core::SdkState::kDestroyed;
    if (Forked()) return core::SdkState::kNotReady;
    if (KeyReady(key)) return core::SdkState::kReady;
    // The cache holds the first key's definitions and memberships; they are good enough to evaluate with.
    const bool default_identity = ClientId(key) == ClientId(MakeKey(*device_key_, bucketing_key_));
    return default_identity && !runtime_->IsReady() && runtime_->ReadyFromCache() ? core::SdkState::kReady
                                                                                  : core::SdkState::kNotReady;
}

void Inner::WaitDestroyed() {
    if (dispatcher_ && dispatcher_->OnDispatcherThread()) return;
    std::unique_lock<std::mutex> lock(destroy_mutex_);
    if (destroyer_ == std::this_thread::get_id()) return;
    destroy_cv_.wait(lock, [this] { return destroy_done_; });
}

void Inner::Destroy() {
    if (destroyed_.exchange(true)) {
        logger_.Debug("factory", "Factory already destroyed.");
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
        logger_.Info("factory",
                     "Factory destroy called after fork(): its threads belong to the parent process, nothing to stop.");
        AbandonBackends();
        return;
    }
    const auto destroy_started = std::chrono::steady_clock::now();
    const auto deadline = destroy_started + flush_timeout_;
    logger_.Info("factory", "Factory destroy called, stopping tasks.");
    std::shared_ptr<Inner> shared_noop;
    {
        std::lock_guard<std::mutex> lock(noop_mutex_);
        shared_noop = shared_noop_;
    }
    if (shared_noop) shared_noop->Destroy();
    {
        // Wakes the callers waiting for a key to become ready.
        std::lock_guard<std::mutex> lock(ready_mutex_);
    }
    ready_cv_.notify_all();
    if (ready_timer_) ready_timer_->Stop();
    if (runtime_) runtime_->stop();
    if (local_) local_->stop();
    if (dispatcher_) dispatcher_->Stop(deadline);
    if (registered_.exchange(false)) UnregisterFactory(sdk_key_);
    logger_.Info("factory", "Factory destroyed in " +
                                std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                   std::chrono::steady_clock::now() - destroy_started)
                                                   .count()) +
                                " ms.");
}

bool Inner::Flush(std::chrono::milliseconds timeout) {
    if (IsDestroyed() || ForkedCall("flush")) return false;
    if (runtime_) {
        if (runtime_->recorder()->consent() != runtime::Consent::kGranted) {
            const auto [impressions, events] = runtime_->recorder()->Pending();
            if (impressions + events == 0) return true;
            logger_.Warning("factory", "Flush did not send " + std::to_string(impressions) + " impression(s) and " +
                                           std::to_string(events) +
                                           " event(s): user consent is not granted, so they stay queued.");
            return false;
        }
        return runtime_->Flush(timeout);
    }
    return true;
}

void Inner::SetLogLevel(LogLevel level) {
    const LogLevel previous = log_level();
    logger_.SetThreshold(ThresholdFor(level));
    // Written only when the new level shows INFO lines.
    logger_.Info("factory",
                 std::string("Log level changed from ") + LogLevelName(previous) + " to " + LogLevelName(level) + ".");
}

LogLevel Inner::log_level() const { return LevelOf(logger_.threshold()); }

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
    const auto previous = runtime_->recorder()->consent();
    runtime_->recorder()->set_consent(mapped);
    if (previous != mapped) {
        const auto name = [](runtime::Consent c) {
            return c == runtime::Consent::kGranted    ? "GRANTED"
                   : c == runtime::Consent::kDeclined ? "DECLINED"
                                                      : "UNKNOWN";
        };
        logger_.Info("client", std::string("User consent changed from ") + name(previous) + " to " + name(mapped) +
                                   (mapped == runtime::Consent::kGranted ? ": impressions and events are sent."
                                    : mapped == runtime::Consent::kDeclined
                                        ? ": impressions and events are not sent."
                                        : ": impressions and events are kept until consent is given."));
    }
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

void Inner::On(SdkEvent event, EventHandler handler) {
    On(device_key_ ? MakeKey(*device_key_, bucketing_key_) : Key(""), event, std::move(handler));
}

void Inner::On(const Key& key, SdkEvent event, EventHandler handler) {
    if (ForkedCall("on")) return;
    if (noop_) {
        if (noop_client_side_ && dispatcher_ && event == SdkEvent::kSdkReadyTimedOut) {
            dispatcher_->RegisterHandler(event, std::move(handler));
        }
        return;
    }
    if (ClientDestroyed(key)) {
        if (event != SdkEvent::kSdkReadyTimedOut) return;
        const std::string scope = ScopeOf(key);
        bool notify = false;
        {
            std::lock_guard<std::mutex> lock(keys_mutex_);
            notify = destroyed_timeout_scopes_.insert(scope).second;
        }
        if (notify) dispatcher_->AddScope(scope);
        dispatcher_->RegisterHandler(scope, event, std::move(handler));
        if (notify) dispatcher_->Notify(core::SdkInternalEvent::kSdkReadyTimedOut, scope);
        return;
    }
    dispatcher_->RegisterHandler(ScopeOf(key), event, std::move(handler));
}

std::shared_ptr<const core::ClientData> Inner::data() const {
    if (runtime_) return runtime_->snapshot();
    return local_->data();
}

std::vector<core::Impression> Inner::RecordTreatment(runtime::Operation op, std::int64_t latency_ms,
                                                     std::vector<core::DecoratedImpression> impressions) {
    if (runtime_) return runtime_->recorder()->RecordTreatment(op, latency_ms, std::move(impressions));
    return local_->RecordTreatment(op, latency_ms, std::move(impressions));
}

bool Inner::RecordEvent(core::Event event, std::int64_t latency_ms) {
    if (runtime_) return runtime_->recorder()->RecordEvent(std::move(event), latency_ms);
    return local_->RecordEvent(std::move(event), latency_ms);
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
R Inner::Evaluate(core::Method method, const Key& key, const Attributes* attributes, Fallback fallback, Run run) {
    if (ForkedCall(core::MethodName(method))) return fallback();
    const core::SdkState st = StateFor(key);
    if (st == core::SdkState::kNotReady) telemetry_->RecordNotReadyUsage();
    const auto start = std::chrono::steady_clock::now();
    const auto op = runtime::Operation::Eval(method);
    try {
        const auto snap = data();
        const core::Client client(st, *snap, *evaluator_, options_, runtime::NowMs());
        auto outcome = run(client);
        EmitCallLogs(outcome.logs);
        // An evaluation that threw returned its fallback, so the call goes on; it still counts as an exception.
        if (outcome.exception) RecordException(op);
        if (!outcome.impressions.empty()) {
            auto for_listener = RecordTreatment(op, ElapsedMs(start), std::move(outcome.impressions));
            dispatcher_->impressions(std::move(for_listener), attributes);
        }
        return std::move(outcome.result);
    } catch (const std::exception& e) {
        logger_.Error(std::string(core::MethodName(method)) + ": an exception occurred while evaluating: " + e.what());
    } catch (...) {
        logger_.Error(std::string(core::MethodName(method)) + ": an unknown exception occurred while evaluating");
    }
    RecordException(op);
    return fallback();
}

bool Inner::AcceptsKey(const Key& key, const char* op) const {
    if (!device_key_) return true;
    if (ClientDestroyed(key)) {
        logger_.Error(std::string(op) + ": Client has already been destroyed - no calls possible.");
        return false;
    }
    if (flavor_->Serves(key.matching_key)) return true;
    logger_.Error(std::string(op) +
                  ": this factory does not serve that key (it was never requested: ask for factory.client(key) "
                  "first); nothing is evaluated or recorded");
    return false;
}

core::EvaluationResult Inner::Treatment(core::Method method, const Key& key, const std::string& flag,
                                        const Attributes* attributes, const EvaluationOptions* options) {
    if (noop_) return evaluator_->ControlResult(flag, std::nullopt, core::EvaluationError::kNotReady);
    if (!AcceptsKey(key, core::MethodName(method))) {
        return evaluator_->ControlResult(flag, std::nullopt, core::EvaluationError::kInvalidInput);
    }
    return Evaluate<core::EvaluationResult>(
        method, key, attributes, [&] { return ExceptionResult(flag); },
        [&](const core::Client& c) {
            const auto props = PropertiesInput(options);
            return c.GetTreatmentDetails(method, KeyInput(key), core::Input::string(flag), AttributesInput(attributes),
                                         props ? &*props : nullptr);
        });
}

// Nothing resolves a flag set before the key is ready (Dart `treatmentsByFlagSets`): the answer is an empty map
// and no impression is recorded, unlike a single flag or a list, which answer control and record "not ready".
bool Inner::FlagSetsNotReady(core::Method method, const Key& key) {
    if (Forked() || StateFor(key) != core::SdkState::kNotReady) return false;
    telemetry_->RecordNotReadyUsage();
    if (const auto suffix = not_ready_throttle_.Next()) {
        logger_.Warning(std::string(core::MethodName(method)) +
                        ": The SDK is not ready, results may be incorrect. Make sure to wait for SDK readiness before "
                        "using this method; no treatments are returned and no impressions are recorded" +
                        *suffix);
    }
    return true;
}

void Inner::EmitCallLogs(const core::Logs& logs) {
    for (const auto& entry : logs) {
        if (entry.level == core::LogLevel::kError) {
            logger_.Error(entry.message);
        } else if (entry.message.find(core::kNotReadyMessage) == std::string::npos) {
            logger_.Warning(entry.message);
        } else if (const auto suffix = not_ready_throttle_.Next()) {
            logger_.Warning(entry.message + *suffix);
        }
    }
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
    if (!AcceptsKey(key, core::MethodName(method))) return controls(core::EvaluationError::kInvalidInput);
    if (by_sets && FlagSetsNotReady(method, key)) return {};
    const auto fallback = [&] { return controls(std::nullopt); };
    return Evaluate<core::Treatments>(method, key, attributes, fallback, [&](const core::Client& c) {
        const auto props = PropertiesInput(options);
        const auto* p = props ? &*props : nullptr;
        if (by_sets) {
            return c.GetTreatmentsByFlagSets(method, KeyInput(key), NamesInput(targets), AttributesInput(attributes),
                                             p);
        }
        return c.GetTreatments(method, KeyInput(key), NamesInput(targets), AttributesInput(attributes), p);
    });
}

bool Inner::Track(const Key& key, const std::string& traffic_type, const std::string& event_type,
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
            client.Track(core::Input::string(key.matching_key), core::Input::string(traffic_type),
                         core::Input::string(event_type), value ? core::Input::Floating(*value) : core::Input::Null(),
                         properties ? core::Input::FromJson(ToJson(*properties)) : core::Input::Null());
        EmitCallLogs(outcome.logs);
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
    treatments.insert(flag.default_treatment);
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
    if (local_) {
        local_->RecordException(op);
    } else {
        telemetry_->RecordException(op);
    }
}

std::vector<std::string> Inner::Names() {
    if (!ManagerUsable("split_names")) return {};
    if (runtime_) return runtime_->snapshot()->FlagNames();
    try {
        return local_->FlagNames();
    } catch (const runtime::StoreError& e) {
        logger_.Error(std::string("Error reading feature flag names from storage: ") + e.what());
        return {};
    }
}

std::vector<SplitView> Inner::Splits() {
    if (!ManagerUsable("splits")) return {};
    std::vector<SplitView> out;
    if (runtime_) {
        const auto snap = runtime_->snapshot();
        for (const auto& name : snap->FlagNames()) {
            if (const auto* flag = snap->flag(name)) out.push_back(ToView(*flag));
        }
        return out;
    }
    try {
        for (const auto& flag : local_->AllFlags()) out.push_back(ToView(flag));
    } catch (const runtime::StoreError& e) {
        logger_.Error(std::string("Error reading feature flags from storage: ") + e.what());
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
