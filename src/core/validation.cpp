#include "core/validation.hpp"

#include <algorithm>
#include <cstddef>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/pycompat.hpp"
#include "core/unicode.hpp"

namespace split::core {

namespace {

constexpr std::size_t kMaxLength = 250;
constexpr std::size_t kMaxPropertiesLengthBytes = 32768;
constexpr std::size_t kBaseEventSize = 1024;
constexpr std::size_t kStringByteSize = 2;
constexpr std::size_t kBooleanSize = 4;
constexpr std::size_t kNumberSize = 8;
constexpr std::size_t kMaxPropertiesCount = 300;
constexpr std::size_t kMaxEventTypeLength = 80;
constexpr std::size_t kMaxFlagSetLength = 50;
constexpr const char* kEventTypePattern = "^[a-zA-Z0-9][-_.:a-zA-Z0-9]{0,79}$";
constexpr const char* kFlagSetsPattern = "^[a-z0-9][_a-z0-9]{0,49}$";

}  // namespace

void AddError(Logs& logs, std::string message) { logs.push_back({LogLevel::kError, std::move(message)}); }

void AddWarning(Logs& logs, std::string message) { logs.push_back({LogLevel::kWarning, std::move(message)}); }

namespace {

std::size_t CodePointCount(std::string_view text) {
    std::size_t count = 0;
    for (std::size_t i = 0; i < text.size(); ++count) NextCodePoint(text, i);
    return count;
}

std::size_t Utf16Length(std::string_view text) {
    std::size_t count = 0;
    for (std::size_t i = 0; i < text.size();) {
        const char32_t cp = NextCodePoint(text, i);
        count += cp > 0xFFFF ? 2 : 1;
    }
    return count;
}

bool DartTrimCharacter(char32_t cp) { return IsWhitespace(cp) || cp == 0xFEFF; }

std::string DartTrim(std::string_view text) {
    const auto code_points = DecodeUtf8(text);
    std::size_t first = 0;
    std::size_t last = code_points.size();
    while (first < last && DartTrimCharacter(code_points[first])) ++first;
    while (last > first && DartTrimCharacter(code_points[last - 1])) --last;
    std::string out;
    for (std::size_t i = first; i < last; ++i) AppendUtf8(out, code_points[i]);
    return out;
}

// ASCII letters only. Rust's to_lowercase and Python's str.lower also change non-ASCII letters,
// which is a known gap recorded in the spec.
std::string LowercaseAscii(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

bool IsAsciiAlnum(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

bool IsAsciiLowerAlnum(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z'); }

// Any non-ASCII byte fails the character tests, so byte length equals character length here.
bool EventTypeMatches(std::string_view value) {
    if (value.empty() || !IsAsciiAlnum(value[0]) || value.size() > kMaxEventTypeLength) {
        return false;
    }
    for (const char c : value.substr(1)) {
        if (!(IsAsciiAlnum(c) || c == '-' || c == '_' || c == '.' || c == ':')) {
            return false;
        }
    }
    return true;
}

bool FlagSetMatches(std::string_view value) {
    if (value.empty() || !IsAsciiLowerAlnum(value[0]) || value.size() > kMaxFlagSetLength) {
        return false;
    }
    for (const char c : value.substr(1)) {
        if (!(IsAsciiLowerAlnum(c) || c == '_')) {
            return false;
        }
    }
    return true;
}

bool CheckNotNull(Logs& logs, const Input& value, const std::string& name, const std::string& op) {
    if (value.IsNull()) {
        AddError(logs, op + ": you passed a null " + name + ", " + name + " must be a non-empty string.");
        return false;
    }
    return true;
}

bool CheckIsString(Logs& logs, const Input& value, const std::string& name, const std::string& op) {
    if (!value.AsStr()) {
        AddError(logs, op + ": you passed an invalid " + name + ", " + name + " must be a non-empty string.");
        return false;
    }
    return true;
}

bool CheckStringNotEmpty(Logs& logs, std::string_view value, const std::string& name, const std::string& op) {
    if (PyStrip(value).empty()) {
        AddError(logs, op + ": you passed an empty " + name + ", " + name + " must be a non-empty string.");
        return false;
    }
    return true;
}

// Null, string and non-empty checks shared by flag names, traffic types, event types and keys.
std::optional<std::string_view> CheckNonEmptyString(Logs& logs, const Input& value, const std::string& name,
                                                    const std::string& op) {
    if (!CheckNotNull(logs, value, name, op) || !CheckIsString(logs, value, name, op)) {
        return std::nullopt;
    }
    const std::string_view text = *value.AsStr();
    if (!CheckStringNotEmpty(logs, text, name, op)) {
        return std::nullopt;
    }
    return text;
}

bool CheckStringMatches(Logs& logs, std::string_view value, const std::string& op, const char* pattern,
                        const std::string& name, std::size_t length, bool ok) {
    if (!ok) {
        AddError(logs, op + ": you passed " + std::string(value) + ", " + name +
                           " must adhere to the regular expression " + pattern + ". This means " + name +
                           " must be alphanumeric, cannot be more than " + std::to_string(length) +
                           " characters long, and can only include a dash, underscore, period, or colon as separators "
                           "of alphanumeric characters.");
    }
    return ok;
}

// Python `_check_can_convert`: strings pass, finite numbers are converted with a warning.
std::optional<std::string> CheckCanConvert(Logs& logs, const Input& value, const std::string& name,
                                           const std::string& op) {
    if (const auto text = value.AsStr()) {
        return std::string(*text);
    }
    if (value.AsNumber()) {
        std::string converted = value.PyStr();
        AddWarning(logs, op + ": " + name + " " + converted + " is not of type string, converting.");
        return converted;
    }
    AddError(logs, op + ": you passed an invalid " + name + ", " + name + " must be a non-empty string.");
    return std::nullopt;
}

bool CheckKeyNotEmpty(Logs& logs, std::string_view value, const std::string& name, const std::string& op) {
    if (DartTrim(value).empty()) {
        AddError(logs, op + ": you passed an empty " + name + ", " + name + " must be a non-empty string.");
        return false;
    }
    return true;
}

bool CheckValidLength(Logs& logs, std::string_view value, const std::string& name, const std::string& op,
                      AttributeRules rules) {
    const std::size_t length = rules == AttributeRules::kBrowser ? Utf16Length(value) : CodePointCount(value);
    if (length > kMaxLength) {
        AddError(logs, op + ": " + name + " too long - must be " + std::to_string(kMaxLength) + " characters or less.");
        return false;
    }
    return true;
}

std::optional<std::string> CheckValidObjectKey(Logs& logs, const Input& key, const std::string& name,
                                               const std::string& op, AttributeRules rules) {
    if (!CheckNotNull(logs, key, name, op)) {
        return std::nullopt;
    }
    if (rules == AttributeRules::kServer) {
        if (const auto text = key.AsStr(); text && !CheckStringNotEmpty(logs, *text, name, op)) {
            return std::nullopt;
        }
    }
    auto converted = CheckCanConvert(logs, key, name, op);
    if (!converted) return std::nullopt;
    if (rules == AttributeRules::kBrowser) {
        *converted = DartTrim(*converted);
        if (!CheckKeyNotEmpty(logs, *converted, name, op)) return std::nullopt;
    }
    if (!CheckValidLength(logs, *converted, name, op, rules)) return std::nullopt;
    return converted;
}

std::string RemoveEmptySpaces(Logs& logs, std::string_view value, const std::string& name, const std::string& op,
                              AttributeRules rules = AttributeRules::kServer) {
    std::string stripped = rules == AttributeRules::kBrowser ? DartTrim(value) : std::string(PyStrip(value));
    if (stripped != value) {
        AddWarning(logs, op + ": " + name + " '" + std::string(value) + "' has extra whitespace, trimming.");
    }
    return stripped;
}

std::string ConvertStrToLower(Logs& logs, std::string_view value, const std::string& name, const std::string& op) {
    std::string lower = LowercaseAscii(value);
    if (lower != value) {
        AddWarning(logs, op + ": " + name + " '" + std::string(value) +
                             "' should be all lowercase - converting string to lowercase");
    }
    return lower;
}

const char* PropertyTypeName(InputKind kind) {
    switch (kind) {
        case InputKind::kList: return "list";
        case InputKind::kMap: return "dictionary";
        case InputKind::kKey: return "Key";
        default: return "object";
    }
}

// The Python SDK logs the rejected value itself. Only the property name and the value's type are logged here:
// a list or map value can hold user identifiers, and this warning is emitted on every evaluation or track.
Input CleanPropertyValue(Logs& logs, const std::string& name, const Input& element, const std::string& source) {
    if (element.IsPyNumber() || element.AsStr()) return element;
    AddWarning(logs, source + ": Property '" + name + "' has a value of invalid type (" +
                         PropertyTypeName(element.kind()) + "). Setting value to None");
    return Input::Null();
}

std::size_t PropertyValueSize(const Input& value, AttributeRules rules) {
    if (const auto text = value.AsStr()) {
        return rules == AttributeRules::kBrowser ? Utf16Length(*text) * kStringByteSize : CodePointCount(*text);
    }
    if (rules == AttributeRules::kServer) return 0;
    if (value.kind() == InputKind::kBool) return kBooleanSize;
    return value.IsPyNumber() ? kNumberSize : 0;
}

}  // namespace

std::optional<ValidKey> ValidateKey(Logs& logs, const Input& key, const std::string& op, AttributeRules rules) {
    if (!CheckNotNull(logs, key, "key", op)) {
        return std::nullopt;
    }
    if (key.kind() == InputKind::kKey) {
        auto matching = CheckValidObjectKey(logs, key.KeyMatching(), "matching_key", op, rules);
        if (!matching) {
            return std::nullopt;
        }
        auto bucketing = CheckValidObjectKey(logs, key.KeyBucketing(), "bucketing_key", op, rules);
        if (!bucketing) {
            return std::nullopt;
        }
        return ValidKey{std::move(*matching), std::move(*bucketing)};
    }
    auto converted = CheckCanConvert(logs, key, "key", op);
    if (!converted) return std::nullopt;
    if (rules == AttributeRules::kBrowser) {
        *converted = DartTrim(*converted);
        if (!CheckKeyNotEmpty(logs, *converted, "key", op)) return std::nullopt;
    } else if (!CheckStringNotEmpty(logs, *converted, "key", op)) {
        return std::nullopt;
    }
    if (!CheckValidLength(logs, *converted, "key", op, rules)) return std::nullopt;
    return ValidKey{std::move(*converted), std::nullopt};
}

std::optional<std::string> ValidateFeatureFlagName(Logs& logs, const Input& flag, const std::string& op,
                                                   AttributeRules rules) {
    const auto name = CheckNonEmptyString(logs, flag, "feature_flag_name", op);
    if (!name) {
        return std::nullopt;
    }
    if (rules == AttributeRules::kBrowser && DartTrim(*name).empty()) {
        AddError(logs, op + ": you passed an empty feature_flag_name, feature_flag_name must be a non-empty string.");
        return std::nullopt;
    }
    return RemoveEmptySpaces(logs, *name, "feature flag name", op, rules);
}

std::optional<std::string> ValidateManagerFeatureFlagName(Logs& logs, const Input& flag) {
    const auto name = CheckNonEmptyString(logs, flag, "feature_flag_name", "split");
    if (!name) {
        return std::nullopt;
    }
    return std::string(*name);
}

void WarnFlagNotFound(Logs& logs, const std::string& op, std::string_view flag) {
    AddWarning(logs, op + ": you passed \"" + std::string(flag) +
                         "\" that does not exist in this environment, please double check what Feature flags exist in "
                         "the Split user interface.");
}

std::optional<std::vector<std::string>> ValidateFeatureFlagsGetTreatments(Logs& logs, const std::string& op,
                                                                          const Input& flags, AttributeRules rules) {
    const std::string empty_message = op + ": feature flag names must be a non-empty array.";
    if (flags.kind() != InputKind::kList || flags.items().empty()) {
        AddError(logs, empty_message);
        return std::nullopt;
    }
    std::vector<std::string> names;
    for (const Input& item : flags.items()) {
        if (item.IsNull() || !CheckIsString(logs, item, "feature flag name", op)) {
            continue;
        }
        const std::string_view text = *item.AsStr();
        if (!CheckStringNotEmpty(logs, text, "feature flag name", op)) {
            continue;
        }
        std::string name;
        if (rules == AttributeRules::kBrowser) {
            name = DartTrim(text);
            if (name.empty()) {
                AddError(logs,
                         op + ": you passed an empty feature flag name, feature flag name must be a non-empty string.");
                continue;
            }
            if (name != text) {
                AddWarning(logs,
                           op + ": feature flag name '" + std::string(text) + "' has extra whitespace, trimming.");
            }
        } else {
            name = RemoveEmptySpaces(logs, text, "feature flag name", op);
        }
        if (std::find(names.begin(), names.end(), name) == names.end()) {
            names.push_back(std::move(name));
        }
    }
    if (names.empty()) {
        AddError(logs, empty_message);
        return std::nullopt;
    }
    return names;
}

std::vector<std::string> ControlTreatmentNames(const Input& flags, AttributeRules rules) {
    std::vector<std::string> names;
    if (flags.kind() != InputKind::kList) {
        return names;
    }
    for (const Input& item : flags.items()) {
        const auto text = item.AsStr();
        if (!text) continue;
        const bool empty = rules == AttributeRules::kBrowser ? DartTrim(*text).empty() : PyStrip(*text).empty();
        if (empty) continue;
        if (std::find(names.begin(), names.end(), std::string(*text)) == names.end()) {
            names.emplace_back(*text);
        }
    }
    return names;
}

std::optional<Input> ValidateAttributes(Logs& logs, const Input& attributes, const std::string& op,
                                        AttributeRules rules) {
    if (attributes.IsNull()) return Input::Null();
    if (attributes.kind() != InputKind::kMap) {
        AddError(logs, op + ": attributes must be of type dictionary.");
        return std::nullopt;
    }
    if (rules == AttributeRules::kServer) return attributes;
    // The entries are kept as they are, not converted through JSON: JSON has no NaN or Infinity, and the evaluator
    // must see a non-finite number as a value (a numeric rule fails, and its negation matches), as in Dart.
    std::vector<std::string> keys;
    std::vector<Input> values;
    std::unordered_map<std::string, std::size_t> index;
    for (std::size_t i = 0; i < attributes.keys().size(); ++i) {
        const std::string& name = attributes.keys()[i];
        if (name.empty()) {
            AddWarning(logs, op + ": attribute name must be a non-empty string. Ignored entry with empty key.");
            continue;
        }
        const auto [existing, added] = index.emplace(name, keys.size());
        if (!added) {
            values[existing->second] = attributes.items()[i];
            continue;
        }
        keys.push_back(name);
        values.push_back(attributes.items()[i]);
    }
    return Input::Map(std::move(keys), std::move(values));
}

std::optional<std::string> ValidateTrackKey(Logs& logs, const Input& key, AttributeRules rules) {
    if (!CheckNotNull(logs, key, "key", "track")) {
        return std::nullopt;
    }
    auto converted = CheckCanConvert(logs, key, "key", "track");
    if (!converted) return std::nullopt;
    if (rules == AttributeRules::kBrowser) {
        *converted = DartTrim(*converted);
        if (!CheckKeyNotEmpty(logs, *converted, "key", "track")) return std::nullopt;
    } else if (!CheckStringNotEmpty(logs, *converted, "key", "track")) {
        return std::nullopt;
    }
    if (!CheckValidLength(logs, *converted, "key", "track", rules)) return std::nullopt;
    return converted;
}

std::optional<std::string> ValidateTrafficType(Logs& logs, const Input& traffic_type, bool validate_existence,
                                               const std::function<bool(std::string_view)>& exists) {
    const auto value = CheckNonEmptyString(logs, traffic_type, "traffic_type", "track");
    if (!value) {
        return std::nullopt;
    }
    std::string lower = ConvertStrToLower(logs, *value, "traffic type", "track");
    if (validate_existence && !exists(lower)) {
        AddWarning(logs, "track: Traffic Type " + lower +
                             " does not have any corresponding Feature flags in this environment, make sure you're "
                             "tracking your events to a valid traffic type defined in the Split user interface.");
    }
    return lower;
}

std::optional<std::string> ValidateEventType(Logs& logs, const Input& event_type) {
    const auto value = CheckNonEmptyString(logs, event_type, "event_type", "track");
    if (!value) {
        return std::nullopt;
    }
    if (!CheckStringMatches(logs, *value, "track", kEventTypePattern, "an event name", kMaxEventTypeLength,
                            EventTypeMatches(*value))) {
        return std::nullopt;
    }
    return std::string(*value);
}

ValueResult ValidateValue(Logs& logs, const Input& value) {
    if (value.IsNull()) {
        return {true, std::nullopt};
    }
    if (auto number = value.AsNumber()) {
        return {true, std::move(number)};
    }
    AddError(logs, "track: value must be a number.");
    return {false, std::nullopt};
}

ValidProperties ValidateProperties(Logs& logs, const Input& properties, const std::string& source,
                                   AttributeRules rules) {
    std::size_t size = kBaseEventSize;
    if (properties.IsNull()) {
        return {true, std::nullopt, size};
    }
    if (properties.kind() != InputKind::kMap) {
        AddError(logs, source + ": properties must be of type dictionary.");
        return {false, std::nullopt, 0};
    }
    Json valid = Json::object();
    const auto& keys = properties.keys();
    const auto& values = properties.items();
    for (std::size_t i = 0; i < keys.size(); ++i) {
        const std::string& name = keys[i];
        const Input& element = values[i];
        valid[name] = nullptr;
        size += rules == AttributeRules::kBrowser ? Utf16Length(name) * kStringByteSize : CodePointCount(name);
        if (element.IsNull()) continue;
        const Input chosen = CleanPropertyValue(logs, name, element, source);
        size += PropertyValueSize(chosen, rules);
        valid[name] = chosen.ToJson();
        if (size > kMaxPropertiesLengthBytes) {
            AddError(logs, source + ": The maximum size allowed for the properties is 32768 bytes. Current one is " +
                               std::to_string(size) + " bytes. Event not queued");
            return {false, std::nullopt, size};
        }
    }
    if (valid.size() > kMaxPropertiesCount) {
        AddWarning(logs, source + ": Event has more than 300 properties. Some of them will be trimmed when processed");
    }
    return {true, valid.empty() ? std::nullopt : std::optional<Json>(valid), size};
}

bool ValidateFactoryInstantiation(Logs& logs, const Input& sdk_key) {
    if (const auto text = sdk_key.AsStr(); text && *text == "localhost") {
        return true;
    }
    return CheckNonEmptyString(logs, sdk_key, "sdk_key", "factory_instantiation").has_value();
}

std::vector<std::string> ValidateFlagSets(Logs& logs, const Input& flag_sets, const std::string& op) {
    if (flag_sets.kind() != InputKind::kList) {
        AddWarning(logs, op + ": flag sets parameter type should be list object, parameter is discarded");
        return {};
    }
    std::set<std::string> sanitized;
    for (const Input& item : flag_sets.items()) {
        if (!CheckNotNull(logs, item, "flag set", op) || !CheckIsString(logs, item, "flag set", op)) {
            continue;
        }
        const std::string trimmed = RemoveEmptySpaces(logs, *item.AsStr(), "flag set", op);
        const std::string flag_set = ConvertStrToLower(logs, trimmed, "flag set", op);
        if (CheckStringMatches(logs, flag_set, op, kFlagSetsPattern, "a flag set", kMaxFlagSetLength,
                               FlagSetMatches(flag_set))) {
            sanitized.insert(flag_set);
        }
    }
    return std::vector<std::string>(sanitized.begin(), sanitized.end());
}

}  // namespace split::core
