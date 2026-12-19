#include "core/client.hpp"

#include <algorithm>
#include <tuple>
#include <utility>

#include "core/json.hpp"
#include "core/labels.hpp"

namespace split::core {

void ClientData::Prefetch(std::optional<std::string_view>, const std::vector<std::string>&) const {}

const char* MethodName(Method method) noexcept {
    switch (method) {
        case Method::kTreatment: return "get_treatment";
        case Method::kTreatmentWithConfig: return "get_treatment_with_config";
        case Method::kTreatments: return "get_treatments";
        case Method::kTreatmentsWithConfig: return "get_treatments_with_config";
        case Method::kTreatmentsByFlagSet: return "get_treatments_by_flag_set";
        case Method::kTreatmentsByFlagSets: return "get_treatments_by_flag_sets";
        case Method::kTreatmentsWithConfigByFlagSet: return "get_treatments_with_config_by_flag_set";
        case Method::kTreatmentsWithConfigByFlagSets: return "get_treatments_with_config_by_flag_sets";
    }
    return "";
}

Client::Client(SdkState state, const ClientData& data, const Evaluator& evaluator, ClientOptions options,
               std::int64_t now_ms)
    : state_(state), data_(data), evaluator_(evaluator), options_(options), now_ms_(now_ms) {}

TreatmentWithConfig Client::Fallback(std::string_view flag) const {
    const auto resolved = evaluator_.fallback().Resolve(flag, "");
    return {std::get<0>(resolved), std::get<1>(resolved)};
}

EvaluationResult Client::Unevaluated(std::string_view flag, EvaluationError error) const {
    const TreatmentWithConfig control = Fallback(flag);
    return {control.treatment, control.config, std::nullopt, std::nullopt, false, error, std::nullopt};
}

Treatments Client::Fallbacks(std::vector<std::string> names) const {
    Treatments out;
    out.reserve(names.size());
    for (std::string& name : names) {
        TreatmentWithConfig control = Fallback(name);
        out.emplace_back(std::move(name), std::move(control));
    }
    return out;
}

std::optional<std::string> Client::OptionsProperties(Logs& logs, const Input* properties, const std::string& op) const {
    if (properties == nullptr || properties->IsNull()) {
        return std::nullopt;
    }
    const ValidProperties checked = ValidateProperties(logs, *properties, op, options_.attribute_rules);
    if (!checked.valid || !checked.properties) {
        return std::nullopt;
    }
    return JsonDumps(*checked.properties);
}

namespace {

template <typename T>
Outcome<T> MakeOutcome(T result, Logs logs) {
    return {std::move(result), std::move(logs), {}, false};
}

}  // namespace

std::optional<DecoratedImpression> Client::impression(std::string_view key, const std::optional<std::string>& bucketing,
                                                      std::string_view flag, const EvaluationResult& result,
                                                      const std::optional<std::string>& properties) const {
    if (result.label && result.label->find(labels::kSplitNotFound) != std::string::npos) {
        return std::nullopt;
    }
    Impression recorded;
    recorded.key_name = std::string(key);
    recorded.feature = std::string(flag);
    recorded.treatment = result.treatment;
    recorded.label = options_.labels_enabled ? result.label : std::nullopt;
    recorded.change_number = result.change_number;
    recorded.bucketing_key = bucketing;
    recorded.time = now_ms_;
    recorded.properties = properties;
    return DecoratedImpression{std::move(recorded), result.impressions_disabled};
}

EvaluationResult Client::Evaluate(std::string_view key, const std::optional<std::string>& bucketing,
                                  std::string_view flag, const Json* attributes) const {
    if (state_ == SdkState::kReady) {
        std::optional<std::string_view> view;
        if (bucketing) {
            view = *bucketing;
        }
        return evaluator_.Evaluate(data_, key, view, flag, attributes);
    }
    return evaluator_.ControlResult(flag, labels::kNotReady, EvaluationError::kNotReady);
}

bool Client::CheckUsable(Logs& logs) const {
    switch (state_) {
        case SdkState::kDestroyed: AddError(logs, kDestroyedMessage); return false;
        case SdkState::kNotReady: AddWarning(logs, kNotReadyMessage); return true;
        case SdkState::kReady: return true;
    }
    return true;
}

template <typename T>
void Client::ReportException(Outcome<T>& out, const std::string& op, const std::string& flag,
                             const EvaluationResult& result) {
    if (result.error != EvaluationError::kException) return;
    out.exception = true;
    AddError(out.logs, op + ": an exception occurred while evaluating feature flag " + flag + " (" +
                           result.exception.value_or("unknown error") + "); the 'exception' label is used");
}

Outcome<TreatmentWithConfig> Client::GetTreatment(Method method, const Input& key, const Input& flag,
                                                  const Input& attributes, const Input* properties) const {
    Outcome<EvaluationResult> details = GetTreatmentDetails(method, key, flag, attributes, properties);
    return {TreatmentWithConfig{std::move(details.result.treatment), std::move(details.result.config)},
            std::move(details.logs), std::move(details.impressions), details.exception};
}

Outcome<EvaluationResult> Client::GetTreatmentDetails(Method method, const Input& key, const Input& flag,
                                                      const Input& attributes, const Input* properties) const {
    const std::string op = MethodName(method);
    Logs logs;
    const std::string raw_flag(flag.AsStr().value_or(""));
    if (!CheckUsable(logs)) {
        return MakeOutcome(Unevaluated(raw_flag, EvaluationError::kNotReady), std::move(logs));
    }
    const auto invalid = [&](Logs failed) {
        return MakeOutcome(Unevaluated(raw_flag, EvaluationError::kInvalidInput), std::move(failed));
    };
    const std::optional<ValidKey> parsed = ValidateKey(logs, key, op, options_.attribute_rules);
    if (!parsed) {
        return invalid(std::move(logs));
    }
    const std::optional<std::string> name = ValidateFeatureFlagName(logs, flag, op, options_.attribute_rules);
    if (!name) {
        return invalid(std::move(logs));
    }
    const auto valid_attributes = ValidateAttributes(logs, attributes, op, options_.attribute_rules);
    if (!valid_attributes) {
        return invalid(std::move(logs));
    }
    const std::optional<std::string> encoded = OptionsProperties(logs, properties, op);
    if (state_ == SdkState::kReady) {
        data_.Prefetch(parsed->matching, {*name});
        if (data_.flag(*name) == nullptr) {
            WarnFlagNotFound(logs, op, *name);
        }
    }
    const Json attributes_json = valid_attributes->ToEvaluationJson();
    const Json* attributes_view = attributes_json.is_object() ? &attributes_json : nullptr;
    const EvaluationResult result = Evaluate(parsed->matching, parsed->bucketing, *name, attributes_view);
    Outcome<EvaluationResult> out{result, std::move(logs), {}, false};
    ReportException(out, op, *name, result);
    if (auto recorded = impression(parsed->matching, parsed->bucketing, *name, result, encoded)) {
        out.impressions.push_back(std::move(*recorded));
    }
    return out;
}

Outcome<Treatments> Client::GetTreatments(Method method, const Input& key, const Input& flags, const Input& attributes,
                                          const Input* properties) const {
    const std::string op = MethodName(method);
    Logs logs;
    const auto controls = [&](Logs failed) {
        return MakeOutcome(Fallbacks(ControlTreatmentNames(flags, options_.attribute_rules)), std::move(failed));
    };
    if (!CheckUsable(logs)) {
        return controls(std::move(logs));
    }
    const std::optional<ValidKey> parsed = ValidateKey(logs, key, op, options_.attribute_rules);
    if (!parsed) {
        return controls(std::move(logs));
    }
    const std::optional<std::vector<std::string>> names =
        ValidateFeatureFlagsGetTreatments(logs, op, flags, options_.attribute_rules);
    if (!names) {
        return controls(std::move(logs));
    }
    const auto valid_attributes = ValidateAttributes(logs, attributes, op, options_.attribute_rules);
    if (!valid_attributes) {
        return controls(std::move(logs));
    }
    const std::optional<std::string> encoded = OptionsProperties(logs, properties, op);
    if (state_ == SdkState::kReady) {
        data_.Prefetch(parsed->matching, *names);
        for (const std::string& name : *names) {
            if (data_.flag(name) == nullptr) {
                WarnFlagNotFound(logs, op, name);
            }
        }
    }
    const Json attributes_json = valid_attributes->ToEvaluationJson();
    const Json* attributes_view = attributes_json.is_object() ? &attributes_json : nullptr;
    Outcome<Treatments> out{{}, std::move(logs), {}, false};
    out.result.reserve(names->size());
    for (const std::string& name : *names) {
        const EvaluationResult evaluation = Evaluate(parsed->matching, parsed->bucketing, name, attributes_view);
        ReportException(out, op, name, evaluation);
        if (auto recorded = impression(parsed->matching, parsed->bucketing, name, evaluation, encoded)) {
            out.impressions.push_back(std::move(*recorded));
        }
        out.result.emplace_back(name, TreatmentWithConfig{evaluation.treatment, evaluation.config});
    }
    return out;
}

Outcome<Treatments> Client::GetTreatmentsByFlagSets(Method method, const Input& key, const Input& flag_sets,
                                                    const Input& attributes, const Input* properties) const {
    const std::string op = MethodName(method);
    Logs logs;
    std::vector<std::string> sets = ValidateFlagSets(logs, flag_sets, op);
    if (options_.flag_sets_filter && !options_.flag_sets_filter->empty()) {
        const std::vector<std::string>& filter = *options_.flag_sets_filter;
        const auto outside = [&](const std::string& set) {
            if (std::find(filter.begin(), filter.end(), set) != filter.end()) return false;
            AddWarning(logs, op + ": you passed " + set +
                                 " which is not part of the configured FlagSetsFilter, ignoring Flag Set.");
            return true;
        };
        sets.erase(std::remove_if(sets.begin(), sets.end(), outside), sets.end());
    }
    std::vector<std::string> names = sets.empty() ? std::vector<std::string>{} : data_.FlagNamesBySets(sets);
    if (state_ == SdkState::kReady && !sets.empty()) {
        const auto warn_empty = [&](const std::string& set) {
            AddWarning(logs, op + ": you passed " + set +
                                 " flag set that does not contain cached feature flag names. Please double check "
                                 "what flag sets are in use in the Split user interface.");
        };
        if (names.empty()) {
            for (const std::string& set : sets) warn_empty(set);
        } else if (sets.size() > 1) {
            // Only a call naming several sets, some with flags, needs a lookup per set to say which ones are empty.
            for (const std::string& set : sets) {
                if (data_.FlagNamesBySets({set}).empty()) warn_empty(set);
            }
        }
    }
    if (names.empty()) {
        AddWarning(logs, op + ": No valid Flag set or no feature flags found for evaluating treatments");
        return MakeOutcome(Treatments{}, std::move(logs));
    }
    std::vector<Input> items;
    items.reserve(names.size());
    for (std::string& name : names) {
        items.push_back(Input::string(std::move(name)));
    }
    Outcome<Treatments> inner = GetTreatments(method, key, Input::List(std::move(items)), attributes, properties);
    logs.insert(logs.end(), inner.logs.begin(), inner.logs.end());
    inner.logs = std::move(logs);
    return inner;
}

Outcome<Treatments> Client::GetTreatmentsByFlagSet(Method method, const Input& key, const Input& flag_set,
                                                   const Input& attributes, const Input* properties) const {
    return GetTreatmentsByFlagSets(method, key, Input::List({flag_set}), attributes, properties);
}

Outcome<std::optional<Event>> Client::Track(const Input& key, const Input& traffic_type, const Input& event_type,
                                            const Input& value, const Input& properties) const {
    Logs logs;
    if (state_ == SdkState::kDestroyed) {
        AddError(logs, kDestroyedMessage);
        return MakeOutcome(std::optional<Event>{}, std::move(logs));
    }
    if (state_ == SdkState::kNotReady) {
        AddWarning(logs,
                   "track: the SDK is not ready, results may be incorrect. Make sure to wait for SDK readiness "
                   "before using this method");
    }
    const bool validate_existence = state_ == SdkState::kReady && !options_.localhost;
    const std::optional<std::string> traffic = ValidateTrafficType(
        logs, traffic_type, validate_existence, [this](std::string_view tt) { return data_.TrafficTypeExists(tt); });
    const std::optional<std::string> matching = ValidateTrackKey(logs, key, options_.attribute_rules);
    const std::optional<std::string> event_type_id = ValidateEventType(logs, event_type);
    const ValueResult parsed_value = ValidateValue(logs, value);
    const ValidProperties checked = ValidateProperties(logs, properties, "track", options_.attribute_rules);
    std::optional<Event> event;
    if (matching && traffic && event_type_id && parsed_value.valid && checked.valid) {
        event =
            Event{*matching, *traffic, *event_type_id, parsed_value.number, now_ms_, checked.properties, checked.size};
    }
    return MakeOutcome(std::move(event), std::move(logs));
}

Outcome<const Flag*> Client::ManagerSplit(const Input& flag) const {
    Logs logs;
    if (state_ == SdkState::kDestroyed) {
        AddError(logs, std::string(kDestroyedMessage) + ".");
        return MakeOutcome(static_cast<const Flag*>(nullptr), std::move(logs));
    }
    const std::optional<std::string> name = ValidateManagerFeatureFlagName(logs, flag);
    if (!name) {
        return MakeOutcome(static_cast<const Flag*>(nullptr), std::move(logs));
    }
    data_.Prefetch(std::nullopt, {*name});
    const Flag* found = data_.flag(*name);
    if (state_ == SdkState::kReady && found == nullptr) {
        AddWarning(logs, "split: you passed \"" + *name +
                             "\" that does not exist in this environment, please double check what Feature flags "
                             "exist in the Split user interface.");
        return MakeOutcome(static_cast<const Flag*>(nullptr), std::move(logs));
    }
    if (state_ == SdkState::kNotReady) {
        AddWarning(logs,
                   "split: The SDK is not ready, results may be incorrect. Make sure to wait for SDK readiness "
                   "before using this method");
    }
    return MakeOutcome(found, std::move(logs));
}

}  // namespace split::core
