#ifndef SPLIT_CORE_VALIDATION_HPP_
#define SPLIT_CORE_VALIDATION_HPP_

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/input.hpp"
#include "core/json.hpp"
#include "core/matcher.hpp"

namespace split::core {

// Input validation for the public API, ported from `validation.rs`. Every validator appends
// entries whose text matches the Python SDK exactly.

enum class LogLevel { kWarning, kError };

struct LogEntry {
    LogLevel level;
    std::string message;
};

using Logs = std::vector<LogEntry>;

void AddError(Logs& logs, std::string message);
void AddWarning(Logs& logs, std::string message);

// A validated key. `bucketing` is set only when a Key object was passed.
struct ValidKey {
    std::string matching;
    std::optional<std::string> bucketing;
};

// `number` is set when a value was passed and is a number. `valid` is false when the value
// is not a number.
struct ValueResult {
    bool valid;
    std::optional<Json> number;
};

// Whether an event may be queued, the cleaned properties, and the estimated event size.
struct ValidProperties {
    bool valid;
    std::optional<Json> properties;
    std::size_t size;
};

std::optional<ValidKey> ValidateKey(Logs& logs, const Input& key, const std::string& op,
                                    AttributeRules rules = AttributeRules::kServer);
std::optional<std::string> ValidateFeatureFlagName(Logs& logs, const Input& flag, const std::string& op,
                                                   AttributeRules rules = AttributeRules::kServer);
std::optional<std::string> ValidateManagerFeatureFlagName(Logs& logs, const Input& flag);
void WarnFlagNotFound(Logs& logs, const std::string& op, std::string_view flag);
// Invalid names are dropped, the rest are trimmed and de-duplicated in order.
std::optional<std::vector<std::string>> ValidateFeatureFlagsGetTreatments(
    Logs& logs, const std::string& op, const Input& flags, AttributeRules rules = AttributeRules::kServer);
// Names that get a `control` result when a `GetTreatments*` call cannot evaluate.
std::vector<std::string> ControlTreatmentNames(const Input& flags,
                                                AttributeRules rules = AttributeRules::kServer);
std::optional<Input> ValidateAttributes(Logs& logs, const Input& attributes, const std::string& op,
                                        AttributeRules rules = AttributeRules::kServer);
std::optional<std::string> ValidateTrackKey(Logs& logs, const Input& key,
                                            AttributeRules rules = AttributeRules::kServer);
// `exists` is consulted only when `validate_existence` is true.
std::optional<std::string> ValidateTrafficType(Logs& logs, const Input& traffic_type, bool validate_existence,
                                               const std::function<bool(std::string_view)>& exists);
std::optional<std::string> ValidateEventType(Logs& logs, const Input& event_type);
ValueResult ValidateValue(Logs& logs, const Input& value);
ValidProperties ValidateProperties(Logs& logs, const Input& properties, const std::string& source,
                                   AttributeRules rules = AttributeRules::kServer);
bool ValidateFactoryInstantiation(Logs& logs, const Input& sdk_key);
// Trimmed, lowercased and checked. Invalid sets are dropped, the rest are sorted and unique.
std::vector<std::string> ValidateFlagSets(Logs& logs, const Input& flag_sets, const std::string& op);

}  // namespace split::core

#endif
