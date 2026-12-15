#ifndef SPLIT_SERVER_SIDE_CONFIGS_HPP_
#define SPLIT_SERVER_SIDE_CONFIGS_HPP_

// Harness Configs and AI configs for C++ (beta).
//
//     split::ConfigsClient configs("YOUR_SDK_KEY");
//     configs.BlockUntilReady(std::chrono::seconds(10));
//
//     split::AiConfigResult ai = configs.GetAiConfig("support-bot", "user-1");
//     if (ai.llm_call) call_model(ai.llm_call->provider, ai.llm_call->model, ai.llm_call->user_prompt);
//
//     split::ConfigResult plain = configs.GetConfig("checkout-limits", "user-1", &attributes);
//     // plain.variant is the variant name, plain.value its JSON object ("{}" when it has none).
//
//     for (const split::ConfigView& view : configs.Configs()) { /* every variant and its value */ }
//     configs.Destroy();
//
// A config is a named set of variants, each holding a JSON object, plus targeting rules that pick
// a variant for a key. An AI config is a config of type `ai`; its `llm_call` subtype carries the
// provider, model, prompts and sampling settings of one model call, which GetAiConfig parses
// for you. This client follows the Harness Go, Python and Node Configs SDKs, whose wire protocol
// is in beta: confirm the endpoints and behaviour with Harness before relying on it in production.
//
// What it does not do yet: segment-based targeting (a config with a segment rule evaluates to
// the fallback), streaming updates (it polls), and tracking events.
//
// Like the other entry points, every method is safe to call from any thread and none throws
// except the constructor and BlockUntilReady. Built only when the library is configured with
// SPLIT_CONFIGS=ON (the default).

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "split/config.hpp"
#include "split/types.hpp"

namespace split {

namespace detail {
class ConfigsInner;
}

struct ConfigsOptions {
    using Millis = std::chrono::milliseconds;

    // Base URLs of the configs and events services, with the `/api` suffix.
    std::string configs_url = "https://configs.split.io/api";
    std::string events_url = "https://events.split.io/api";
    // How often the configs are fetched, and how often impressions are sent.
    Millis polling_interval{60'000};
    Millis impressions_push_interval{60'000};
    std::size_t impressions_queue_size = 10'000;
    // Connect and read timeout of every request.
    Millis request_timeout{10'000};
    // How long Destroy() may spend sending the queued impressions.
    Millis flush_timeout{5'000};
    // Keep trying the first fetch in the background until it succeeds.
    bool retry_enabled = true;
    // Record the targeting rule that matched with each impression.
    bool labels_enabled = true;
    bool ip_addresses_enabled = true;
    // Returned instead of control for a config that cannot be evaluated: `global`, or `by_flag`
    // keyed by config name. `treatment` is the variant name and `config` the value (a JSON
    // object); a missing `config` gives "{}".
    FallbackTreatments fallback_configs;
    std::optional<ProxyConfig> proxy;
    TlsConfig tls;
    // Extra request headers. Headers the SDK sets itself are never overridden.
    std::function<std::map<std::string, std::string>()> header_hook;
    // Receives the SDK's log messages. Without it, warnings and errors go to stderr.
    Logger logger;
};

// The variant a key got and its value.
struct ConfigResult {
    // The variant name; "control" when the config could not be evaluated and no fallback is set.
    std::string variant;
    // The variant's JSON object, serialized. "{}" when it has no value or the value is not an
    // object.
    std::string value;
};

// The payload of an `llm_call` AI config. Fields that are missing, or of the wrong type, are
// left empty or unset; the others are not affected.
struct LlmCall {
    std::string provider;
    std::string model;
    std::string system_prompt;
    std::string user_prompt;
    std::optional<double> temperature;
    std::optional<double> top_p;
    std::optional<std::int64_t> max_tokens;
};

struct AiConfigResult {
    std::string variant;
    std::string value;
    // Set when the config is a supported AI config (`llm_call`) and a variant was resolved.
    std::optional<LlmCall> llm_call;
};

// A config as stored: its variants, for listing what a config can serve.
struct ConfigView {
    std::string name;
    // "standard" or "ai".
    std::string type;
    // The AI kind (`llm_call`); empty for a standard config.
    std::string subtype;
    // The variant served to a key no rule matches (and when no target is given).
    std::string default_variant;
    // Every variant the config can serve, with its serialized JSON object ("{}" when empty).
    std::map<std::string, std::string> variants;
    std::int64_t change_number = 0;
    // True when a targeting rule needs data this client does not synchronize (segments): the
    // config is served as control.
    bool unsupported = false;
};

// Fetches configs and evaluates them. Cheap to copy; every copy shares one runtime.
class ConfigsClient {
public:
    // Validates the SDK key and the options, then synchronizes in the background; does not wait
    // for readiness. Throws SdkError for an invalid key or options that cannot be used.
    explicit ConfigsClient(const std::string& sdk_key, const ConfigsOptions& options = {});

    // Blocks until the first fetch succeeded or `timeout` elapses; then throws
    // SdkError(kTimeout). The client keeps trying in the background.
    void BlockUntilReady(std::chrono::milliseconds timeout) const;
    bool IsReady() const;
    bool IsDestroyed() const;
    Status status() const;

    // The default variant of `name`, with no targeting and no impression recorded.
    ConfigResult GetConfig(const std::string& name) const;
    // The variant `key` gets. Records an impression, except for a config that does not exist.
    ConfigResult GetConfig(const std::string& name, const Key& key, const Attributes* attributes = nullptr,
                           const EvaluationOptions* options = nullptr) const;

    // The same for an AI config, with the `llm_call` parsed. A config that is not an `llm_call`
    // AI config returns control and records an impression labeled `exception`.
    AiConfigResult GetAiConfig(const std::string& name) const;
    AiConfigResult GetAiConfig(const std::string& name, const Key& key, const Attributes* attributes = nullptr,
                               const EvaluationOptions* options = nullptr) const;

    // What is stored; empty before readiness and after destroy.
    std::vector<std::string> ConfigNames() const;
    std::vector<ConfigView> Configs() const;
    std::optional<ConfigView> config(const std::string& name) const;

    // Sends the queued impressions now, for at most `timeout`. True when none is left.
    bool Flush(std::chrono::milliseconds timeout = std::chrono::seconds(5)) const;

    // Sends the queued impressions (bounded by ConfigsOptions::flush_timeout), stops the
    // background threads and makes every call return control. Idempotent.
    void Destroy() const;

private:
    std::shared_ptr<detail::ConfigsInner> inner_;
};

}  // namespace split

#endif
