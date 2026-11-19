#include "split/server_side/configs.hpp"

#include <algorithm>
#include <atomic>

#include "core/labels.hpp"
#include "core/validation.hpp"
#include "runtime/fork.hpp"
#include "sdk/evaluation_args.hpp"
#include "sdk/evaluation_mode.hpp"
#include "sdk/inner.hpp"
#include "server_side/configs_core.hpp"
#include "server_side/configs_runtime.hpp"
#include "server_side/flavor.hpp"
#include "split/version.hpp"

namespace split {
namespace detail {

namespace {

constexpr const char* kEmptyObject = "{}";
constexpr const char* kDestroyedMessage = "Client has already been destroyed - no calls possible";
constexpr std::chrono::milliseconds kMinInterval{1000};

// A non-positive period means "not set" and falls back to the default (as RuntimeConfig::NormalizeRates
// does); a positive one below the minimum is raised to it.
std::chrono::milliseconds Interval(std::chrono::milliseconds requested, std::chrono::milliseconds fallback) {
    if (requested <= std::chrono::milliseconds(0)) return fallback;
    return std::max(requested, kMinInterval);
}

core::Input KeyInput(const Key& key) {
    if (!key.bucketing_key) return core::Input::string(key.matching_key);
    return core::Input::key(core::Input::string(key.matching_key), core::Input::string(*key.bucketing_key));
}

// `text` when it is a JSON object, else "{}".
std::string ObjectText(const std::optional<std::string>& text) {
    if (!text) return kEmptyObject;
    const core::Json parsed = core::Json::parse(*text, nullptr, false);
    return parsed.is_object() ? *text : std::string(kEmptyObject);
}

std::optional<LlmCall> LlmCallFrom(const std::string& value) {
    const core::Json parsed = core::Json::parse(value, nullptr, false);
    if (!parsed.is_object()) return std::nullopt;
    const core::configs::LlmCall call = core::configs::ParseLlmCall(parsed);
    return LlmCall{call.provider,    call.model, call.system_prompt, call.user_prompt,
                   call.temperature, call.top_p, call.max_tokens};
}

ConfigView ViewOf(const core::Flag& flag) {
    ConfigView view;
    view.name = flag.name;
    view.type = flag.config_type.empty() ? core::configs::kTypeStandard : flag.config_type;
    view.subtype = flag.config_subtype;
    view.default_variant = flag.default_treatment;
    view.change_number = flag.change_number;
    view.unsupported = flag.unsupported_matcher;
    for (const auto& [variant, value] : flag.configurations) view.variants[variant] = ObjectText(value);
    // A variant the rules serve but that has no value of its own is still a variant.
    view.variants.emplace(flag.default_treatment, kEmptyObject);
    for (const auto& condition : flag.conditions) {
        for (const auto& partition : condition.partitions) view.variants.emplace(partition.treatment, kEmptyObject);
    }
    return view;
}

core::FallbackTreatmentsConfig SanitizedFallbacks(const ConfigsOptions& options, core::Logs& logs) {
    core::FallbackTreatmentsConfig fallback;
    if (options.fallback_configs.global) {
        fallback.global = core::FallbackTreatment{options.fallback_configs.global->treatment,
                                                  options.fallback_configs.global->config};
    }
    for (const auto& [name, treatment] : options.fallback_configs.by_flag) {
        fallback.by_flag.emplace(name, core::FallbackTreatment{treatment.treatment, treatment.config});
    }
    auto [clean, warnings] = fallback.sanitized();
    for (auto& warning : warnings) core::AddWarning(logs, std::move(warning));
    return std::move(clean);
}

runtime::RuntimeConfig MakeRuntimeConfig(const std::string& sdk_key, const ConfigsOptions& options,
                                         const runtime::Logger& logger) {
    runtime::RuntimeConfig rc(sdk_key, runtime::MakeServerSideFlavor(), ServerSideSdkVersion());
    rc.logger = logger;
    rc.connect_timeout = options.request_timeout;
    rc.read_timeout = options.request_timeout;
    rc.retry_enabled = options.retry_enabled;
    rc.ip_addresses_enabled = options.ip_addresses_enabled;
    rc.labels_enabled = options.labels_enabled;
    rc.header_hook = options.header_hook;
    rc.flush_timeout = options.flush_timeout;
    if (options.proxy) {
        rc.proxy = runtime::ProxyConfig{options.proxy->url, options.proxy->basic_auth, options.proxy->bearer_token};
    }
    rc.tls.ca_pem = options.tls.ca_pem;
    rc.tls.client_identity_pem = options.tls.client_identity_pem;
    rc.tls.pinned_public_keys = options.tls.pinned_public_keys;
    return rc;
}

}  // namespace

// What one evaluation produced, before it becomes a public result.
struct Resolved {
    core::EvaluationResult result;
    std::shared_ptr<const runtime::Snapshot> snapshot;
    const core::Flag* flag = nullptr;
    // The config is an AI config this SDK cannot parse; the call returns control.
    bool unsupported_ai = false;
};

class ConfigsInner {
public:
    ConfigsInner(const std::string& sdk_key, const ConfigsOptions& options)
        : logger_(MakeLogger(options.logger)), fork_generation_(runtime::ForkGeneration()) {
        core::Logs logs;
        const bool valid = core::ValidateFactoryInstantiation(logs, core::Input::string(sdk_key));
        Emit(logger_, logs);
        if (!valid) throw SdkError(SdkError::Kind::kInvalidSdkKey, "configs client: you passed an invalid sdk_key");
        logs.clear();
        evaluator_ = MakeEvaluator(EvaluationMode::kLocal, SanitizedFallbacks(options, logs));
        Emit(logger_, logs);
        labels_enabled_ = options.labels_enabled;
        try {
            runtime::ConfigsRuntimeOptions ro;
            ro.configs_url = options.configs_url;
            ro.events_url = options.events_url;
            ro.poll_interval = Interval(options.polling_interval, ConfigsOptions{}.polling_interval);
            ro.impressions_interval =
                Interval(options.impressions_push_interval, ConfigsOptions{}.impressions_push_interval);
            ro.impressions_queue_size = std::max<std::size_t>(options.impressions_queue_size, 1);
            ro.flush_timeout = options.flush_timeout;
            runtime_ = std::make_unique<runtime::ConfigsRuntime>(MakeRuntimeConfig(sdk_key, options, logger_), ro);
        } catch (const std::exception& e) {
            throw SdkError(SdkError::Kind::kStart, std::string("could not start the configs client: ") + e.what());
        }
    }

    // A client inherited through fork() has no threads in the child: its threads and their locks
    // are never touched, and the runtime is never destroyed (see runtime/fork.hpp).
    ~ConfigsInner() {
        if (Forked()) runtime::AbandonAfterFork(runtime_.release());
    }

    bool Forked() const noexcept { return runtime::ForkGeneration() != fork_generation_; }

    bool IsDestroyed() const { return destroyed_.load(); }
    bool IsReady() const { return !IsDestroyed() && !Forked() && runtime_->IsReady(); }
    Status status() const {
        if (Forked()) return Status{};
        const runtime::Status s = runtime_->status();
        Status out;
        out.ready = s.ready;
        out.mode = s.mode == runtime::SyncMode::kPolling ? SyncMode::kPolling : SyncMode::kIdle;
        const auto it = s.last_successful_sync.find(runtime::Resource::kFlags);
        if (it != s.last_successful_sync.end()) out.last_flags_sync_ms = it->second;
        return out;
    }

    void BlockUntilReady(std::chrono::milliseconds timeout) {
        if (IsDestroyed()) throw SdkError(SdkError::Kind::kStart, kDestroyedMessage);
        if (ForkedCall()) throw SdkError(SdkError::Kind::kStart, kForkedMessage);
        if (!runtime_->WaitReady(timeout)) {
            throw SdkError(SdkError::Kind::kTimeout, "the configs client was not ready within the timeout");
        }
    }

    bool Flush(std::chrono::milliseconds timeout) {
        return !IsDestroyed() && !ForkedCall() && runtime_->Flush(timeout);
    }

    void Destroy() {
        if (destroyed_.exchange(true)) return;
        if (Forked()) {
            runtime::AbandonAfterFork(runtime_.release());
            return;
        }
        runtime_->stop();
    }

    // The default variant, with no target and no impression.
    Resolved DefaultOf(const std::string& name, bool ai) {
        Resolved r;
        if (!Usable(name, true, r)) return r;
        r.snapshot = runtime_->snapshot();
        r.flag = r.snapshot->flag(name);
        if (r.flag == nullptr) {
            logger_.Warning("Config " + name + " does not exist");
            r.result = evaluator_->ControlResult(name, std::nullopt, core::EvaluationError::kFlagNotFound);
            return r;
        }
        r.result.treatment = r.flag->default_treatment;
        const auto value = r.flag->configurations.find(r.flag->default_treatment);
        if (value != r.flag->configurations.end()) r.result.config = value->second;
        r.unsupported_ai = ai && !core::configs::IsLlmCall(*r.flag);
        if (r.unsupported_ai) logger_.Warning("AI Config subtype is not supported, currently only `llm_call` is.");
        return r;
    }

    // The variant `key` gets; records the impression.
    Resolved Evaluate(core::Method method, const std::string& name, const Key& key, const Attributes* attributes,
                      const EvaluationOptions* options) {
        Resolved r;
        if (!Usable(name, false, r)) return r;
        r.snapshot = runtime_->snapshot();
        const core::SdkState state = runtime_->IsReady() ? core::SdkState::kReady : core::SdkState::kNotReady;
        const core::Client client(state, *r.snapshot, *evaluator_, core::ClientOptions{labels_enabled_, false},
                                  runtime::NowMs());
        const core::Input attrs = attributes ? core::Input::FromJson(ToJson(*attributes)) : core::Input::Null();
        std::optional<core::Input> props;
        if (options && options->properties) props = core::Input::FromJson(ToJson(*options->properties));
        auto outcome = client.GetTreatmentDetails(method, KeyInput(key), core::Input::string(name), attrs,
                                                  props ? &*props : nullptr);
        Emit(logger_, outcome.logs);
        r.result = std::move(outcome.result);
        r.flag = r.snapshot->flag(name);
        r.unsupported_ai = method == core::Method::kAiConfig && r.flag != nullptr && !core::configs::IsLlmCall(*r.flag);
        if (r.unsupported_ai) {
            logger_.Warning("AI Config subtype is not supported, currently only `llm_call` is.");
            r.result = core::EvaluationResult{core::labels::kControl,
                                              std::nullopt,
                                              std::nullopt,
                                              r.result.change_number,
                                              r.result.impressions_disabled,
                                              core::EvaluationError::kException};
        }
        Record(std::move(outcome.impressions), r);
        return r;
    }

    std::vector<ConfigView> Views() const {
        std::vector<ConfigView> out;
        if (IsDestroyed() || ForkedCall()) return out;
        const auto snapshot = runtime_->snapshot();
        for (const auto& name : snapshot->FlagNames()) {
            if (const core::Flag* flag = snapshot->flag(name)) out.push_back(ViewOf(*flag));
        }
        return out;
    }

    std::optional<ConfigView> View(const std::string& name) const {
        if (IsDestroyed() || ForkedCall()) return std::nullopt;
        const auto snapshot = runtime_->snapshot();
        const core::Flag* flag = snapshot->flag(name);
        if (flag == nullptr) return std::nullopt;
        return ViewOf(*flag);
    }

    std::vector<std::string> Names() const {
        return IsDestroyed() || ForkedCall() ? std::vector<std::string>{} : runtime_->snapshot()->FlagNames();
    }

private:
    static constexpr const char* kForkedMessage =
        "this client was created before the process called fork(), so its background threads do not exist in this "
        "child process and it cannot work here. Create a new client in the child after fork(). Calls on this one "
        "return control, and nothing is recorded or sent.";

    // `Forked()`, and when it is, logs once why this client is unusable.
    bool ForkedCall() const {
        if (!Forked()) return false;
        if (!fork_logged_.exchange(true)) logger_.Error(kForkedMessage);
        return true;
    }

    // False, with `r` set to the fallback and the problem logged, when nothing can be evaluated.
    // `require_ready` is for the calls that read the stored default; a targeted evaluation
    // handles a client that is not ready itself, and records the `not ready` impression.
    bool Usable(const std::string& name, bool require_ready, Resolved& r) {
        if (IsDestroyed()) {
            logger_.Error(kDestroyedMessage);
            r.result = evaluator_->ControlResult(name, std::nullopt, core::EvaluationError::kNotReady);
            return false;
        }
        if (ForkedCall()) {
            r.result = evaluator_->ControlResult(name, std::string(core::labels::kException),
                                                 core::EvaluationError::kException);
            return false;
        }
        if (require_ready && !runtime_->IsReady()) {
            logger_.Error("Client is not ready - no calls possible");
            r.result = evaluator_->ControlResult(name, std::nullopt, core::EvaluationError::kNotReady);
            return false;
        }
        return true;
    }

    void Record(std::vector<core::DecoratedImpression> impressions, const Resolved& r) {
        std::vector<core::Impression> out;
        for (auto& decorated : impressions) {
            if (decorated.disabled) continue;
            core::Impression& impression = decorated.impression;
            impression.entity_type =
                r.flag != nullptr ? core::configs::EntityTypeOf(*r.flag) : core::configs::kEntityConfig;
            if (r.unsupported_ai && labels_enabled_) impression.label = core::labels::kException;
            out.push_back(std::move(impression));
        }
        if (!out.empty()) runtime_->Record(std::move(out));
    }

    runtime::Logger logger_;
    // How treatments are computed; never null. See `EvaluationMode`.
    std::shared_ptr<const core::Evaluator> evaluator_ = MakeEvaluator(EvaluationMode::kLocal, {});
    bool labels_enabled_ = true;
    std::atomic<bool> destroyed_{false};
    std::uint64_t fork_generation_;
    mutable std::atomic<bool> fork_logged_{false};
    std::unique_ptr<runtime::ConfigsRuntime> runtime_;
};

}  // namespace detail

namespace {

using detail::Resolved;

ConfigResult ToResult(const Resolved& r) {
    if (r.unsupported_ai) return ConfigResult{core::labels::kControl, detail::kEmptyObject};
    return ConfigResult{r.result.treatment, detail::ObjectText(r.result.config)};
}

AiConfigResult ToAiResult(const Resolved& r) {
    AiConfigResult out;
    out.variant = r.result.treatment;
    out.value = r.unsupported_ai ? std::string(detail::kEmptyObject) : detail::ObjectText(r.result.config);
    if (r.unsupported_ai) return out;
    const bool resolved = !r.result.error && !(r.flag != nullptr && r.flag->unsupported_matcher);
    const bool llm = r.flag != nullptr && core::configs::IsLlmCall(*r.flag);
    // A resolved `llm_call` parses its variant; a fallback parses the configured value.
    if (resolved ? llm : r.result.config.has_value()) out.llm_call = detail::LlmCallFrom(out.value);
    return out;
}

}  // namespace

ConfigsClient::ConfigsClient(const std::string& sdk_key, const ConfigsOptions& options)
    : inner_(std::make_shared<detail::ConfigsInner>(sdk_key, options)) {}

void ConfigsClient::BlockUntilReady(std::chrono::milliseconds timeout) const { inner_->BlockUntilReady(timeout); }
bool ConfigsClient::IsReady() const { return inner_->IsReady(); }
bool ConfigsClient::IsDestroyed() const { return inner_->IsDestroyed(); }
Status ConfigsClient::status() const { return inner_->status(); }

ConfigResult ConfigsClient::GetConfig(const std::string& name) const {
    return ToResult(inner_->DefaultOf(name, false));
}

ConfigResult ConfigsClient::GetConfig(const std::string& name, const Key& key, const Attributes& attributes,
                                      const EvaluationOptions& options) const {
    return ToResult(
        inner_->Evaluate(core::Method::kConfig, name, key, detail::Optional(attributes), detail::Optional(options)));
}

AiConfigResult ConfigsClient::GetAiConfig(const std::string& name) const {
    return ToAiResult(inner_->DefaultOf(name, true));
}

AiConfigResult ConfigsClient::GetAiConfig(const std::string& name, const Key& key, const Attributes& attributes,
                                          const EvaluationOptions& options) const {
    return ToAiResult(
        inner_->Evaluate(core::Method::kAiConfig, name, key, detail::Optional(attributes), detail::Optional(options)));
}

std::vector<std::string> ConfigsClient::ConfigNames() const { return inner_->Names(); }
std::vector<ConfigView> ConfigsClient::Configs() const { return inner_->Views(); }
std::optional<ConfigView> ConfigsClient::config(const std::string& name) const { return inner_->View(name); }
bool ConfigsClient::Flush(std::chrono::milliseconds timeout) const { return inner_->Flush(timeout); }
void ConfigsClient::Destroy() const { inner_->Destroy(); }

}  // namespace split
