#ifndef SPLIT_SERVER_SIDE_CONFIGS_CORE_HPP_
#define SPLIT_SERVER_SIDE_CONFIGS_CORE_HPP_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/json.hpp"
#include "core/model.hpp"

namespace split::core::configs {

// Harness Configs: the wire form of `GET /v1/configs` and its conversion to the definitions the
// evaluator already runs. Ported from the Harness Go Configs SDK (`dtos/configmapper.go`), which
// the Python and Node Configs SDKs follow. Pure: no I/O.

inline constexpr const char* kTypeStandard = "standard";
inline constexpr const char* kTypeAi = "ai";
inline constexpr const char* kSubtypeLlmCall = "llm_call";
// Impression entity types (wire field `et`).
inline constexpr const char* kEntityConfig = "config";
inline constexpr const char* kEntityAiConfig = "ai-config";

// One page of changes. `updated` holds the configs as sent; convert each with `ToFlag`.
struct Changes {
    std::vector<Json> updated;
    std::vector<std::string> removed;
    std::int64_t since = -1;
    std::int64_t till = -1;
};

// Parses the response body. A body without a `configs` object is an empty page. Throws ParseError.
Changes ParseChanges(std::string_view body);

// Converts one wire config to the flag the evaluator runs. A config without targeting serves its
// default variant to everyone. A config with a segment matcher is marked `unsupported_matcher`
// and evaluates to control, because Configs do not synchronize segments yet. Throws ParseError for
// a config that cannot be used.
Flag ToFlag(const Json& config);

// A flag that makes storage drop `name`.
Flag RemovedFlag(const std::string& name, std::int64_t change_number);

// The type of a stored flag as it goes on the wire: `ai-config` for an AI config, else `config`.
const char* EntityTypeOf(const Flag& flag) noexcept;

// An AI config this SDK can parse: type `ai` with the `llm_call` subtype.
bool IsLlmCall(const Flag& flag) noexcept;

// The payload of an `llm_call` AI config. Each field is read on its own: one with a missing value
// or the wrong type stays unset and does not affect the others.
struct LlmCall {
    std::string provider;
    std::string model;
    std::string system_prompt;
    std::string user_prompt;
    std::optional<double> temperature;
    std::optional<double> top_p;
    std::optional<std::int64_t> max_tokens;
};

// `value` is the variant's JSON object; anything else gives an empty LlmCall.
LlmCall ParseLlmCall(const Json& value);

}  // namespace split::core::configs

#endif
