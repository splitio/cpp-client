// Executor for the `validation` case kind: drives the pure client facade.

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "cases.hpp"
#include "core/client.hpp"
#include "core/error.hpp"
#include "core/input.hpp"

namespace split_conformance {

using namespace split::core;

namespace {

class Data : public ClientData {
public:
    std::unordered_map<std::string, Flag> flags;

    const Flag* flag(std::string_view name) const override {
        const auto it = flags.find(std::string(name));
        return it == flags.end() ? nullptr : &it->second;
    }
    const RuleBasedSegment* rule_based_segment(std::string_view) const override { return nullptr; }
    bool SegmentContains(std::string_view, std::string_view) const override { return false; }
    std::vector<std::string> FlagNamesBySets(const std::vector<std::string>& flag_sets) const override {
        std::set<std::string> names;
        for (const auto& entry : flags) {
            for (const std::string& set : flag_sets) {
                if (entry.second.sets.count(set) > 0) {
                    names.insert(entry.first);
                    break;
                }
            }
        }
        return {names.begin(), names.end()};
    }
    bool TrafficTypeExists(std::string_view traffic_type) const override {
        for (const auto& entry : flags) {
            if (entry.second.traffic_type_name == traffic_type) {
                return true;
            }
        }
        return false;
    }
};

const Json& Member(const Json& doc, const char* name) {
    static const Json null;
    if (!doc.is_object()) return null;
    const auto it = doc.find(name);
    return it == doc.end() ? null : *it;
}

std::string StringMember(const Json& value, const char* name) {
    const Json& v = Member(value, name);
    return v.is_string() ? v.get<std::string>() : std::string();
}

// Decodes the case encoding (`$repeat`, `$key`, `$object`) into an API input.
Input Decode(const Json& value) {
    if (value.is_object()) {
        const auto repeat = value.find("$repeat");
        if (repeat != value.end() && repeat->is_array()) {
            const std::string text =
                !repeat->empty() && (*repeat)[0].is_string() ? (*repeat)[0].get<std::string>() : "";
            const auto times = static_cast<std::size_t>(
                repeat->size() > 1 && (*repeat)[1].is_number_unsigned() ? (*repeat)[1].get<std::uint64_t>() : 0);
            std::string out;
            out.reserve(text.size() * times);
            for (std::size_t i = 0; i < times; ++i) out += text;
            return Input::string(std::move(out));
        }
        if (value.contains("$key")) {
            const Json& raw = value.at("$key");
            return Input::key(Decode(Member(raw, "matchingKey")), Decode(Member(raw, "bucketingKey")));
        }
        if (value.contains("$object")) {
            return Input::Object();
        }
        std::vector<std::string> keys;
        std::vector<Input> values;
        for (auto it = value.begin(); it != value.end(); ++it) {
            keys.push_back(it.key());
            values.push_back(Decode(it.value()));
        }
        return Input::Map(std::move(keys), std::move(values));
    }
    if (value.is_array()) {
        std::vector<Input> items;
        for (const Json& item : value) items.push_back(Decode(item));
        return Input::List(std::move(items));
    }
    return Input::FromJson(value);
}

const char* LevelName(LogLevel level) { return level == LogLevel::kError ? "error" : "warning"; }

Json LogsJson(const Logs& logs) {
    Json out = Json::array();
    for (const LogEntry& entry : logs) {
        out.push_back(Json{{"level", LevelName(entry.level)}, {"message", entry.message}});
    }
    return out;
}

Json OptionalString(const std::optional<std::string>& value) { return value ? Json(*value) : Json(); }

Json ImpressionsJson(const std::vector<DecoratedImpression>& impressions) {
    std::vector<Json> seen;
    seen.reserve(impressions.size());
    for (const DecoratedImpression& decorated : impressions) {
        const Impression& i = decorated.impression;
        seen.push_back(Json{{"feature", i.feature},
                            {"treatment", i.treatment},
                            {"label", OptionalString(i.label)},
                            {"keyName", i.key_name},
                            {"bucketingKey", OptionalString(i.bucketing_key)}});
    }
    std::sort(seen.begin(), seen.end(), [](const Json& a, const Json& b) { return a.at("feature") < b.at("feature"); });
    return Json(seen);
}

Json TreatmentsJson(const Treatments& result, bool with_config) {
    Json map = Json::object();
    for (const auto& entry : result) {
        map[entry.first] =
            with_config ? Json{{"treatment", entry.second.treatment}, {"config", OptionalString(entry.second.config)}}
                        : Json(entry.second.treatment);
    }
    return map;
}

struct CallResult {
    Json result;
    Logs logs;
    std::vector<DecoratedImpression> impressions;
};

CallResult RunCall(const Client& client, const Json& call) {
    const Input key = Decode(Member(call, "key"));
    const Input attributes = Decode(Member(call, "attributes"));
    const std::string method = StringMember(call, "method");
    if (method == "manager_split") {
        const auto outcome = client.ManagerSplit(Decode(Member(call, "flag")));
        return {outcome.result == nullptr ? Json() : Json(outcome.result->name), outcome.logs, outcome.impressions};
    }
    if (method == "get_treatment" || method == "get_treatment_with_config") {
        const bool with_config = method.size() >= 11 && method.compare(method.size() - 11, 11, "with_config") == 0;
        const auto outcome = client.GetTreatment(with_config ? Method::kTreatmentWithConfig : Method::kTreatment, key,
                                                  Decode(Member(call, "flag")), attributes);
        const Json result = with_config ? Json{{"treatment", outcome.result.treatment},
                                               {"config", OptionalString(outcome.result.config)}}
                                        : Json(outcome.result.treatment);
        return {result, outcome.logs, outcome.impressions};
    }
    if (method == "get_treatments" || method == "get_treatments_with_config") {
        const bool with_config = method.size() >= 11 && method.compare(method.size() - 11, 11, "with_config") == 0;
        const auto outcome = client.GetTreatments(with_config ? Method::kTreatmentsWithConfig : Method::kTreatments, key,
                                                   Decode(Member(call, "flags")), attributes);
        return {TreatmentsJson(outcome.result, with_config), outcome.logs, outcome.impressions};
    }
    if (method == "get_treatments_by_flag_set") {
        const auto outcome = client.GetTreatmentsByFlagSet(Method::kTreatmentsByFlagSet, key,
                                                               Decode(Member(call, "flagSet")), attributes);
        return {TreatmentsJson(outcome.result, false), outcome.logs, outcome.impressions};
    }
    if (method == "get_treatments_by_flag_sets") {
        const auto outcome = client.GetTreatmentsByFlagSets(Method::kTreatmentsByFlagSets, key,
                                                                Decode(Member(call, "flagSets")), attributes);
        return {TreatmentsJson(outcome.result, false), outcome.logs, outcome.impressions};
    }
    if (method == "track") {
        const auto outcome = client.Track(key, Decode(Member(call, "trafficType")), Decode(Member(call, "eventType")),
                                          Decode(Member(call, "value")), Decode(Member(call, "properties")));
        return {Json(outcome.result.has_value()), outcome.logs, outcome.impressions};
    }
    return {Json{{"exception", "ValueError: unknown method " + method}}, {}, {}};
}

}  // namespace

std::vector<CaseResult> RunValidation(const Json& doc) {
    Data data;
    for (const Json& raw : Member(doc, "flags")) {
        try {
            Flag flag = Flag::FromJson(raw);
            data.flags.emplace(flag.name, std::move(flag));
        } catch (const ParseError&) {
        }
    }
    const LocalEvaluator evaluator;
    std::vector<CaseResult> out;
    for (const Json& c : Member(doc, "cases")) {
        const Json& call = Member(c, "call");
        Json result;
        Logs logs;
        std::vector<DecoratedImpression> impressions;
        if (StringMember(call, "method") == "factory") {
            const bool ok = ValidateFactoryInstantiation(logs, Decode(Member(call, "sdkKey")));
            result = ok ? Json("created") : Json("failed");
        } else {
            const std::string state = StringMember(c, "state");
            const SdkState sdk_state = state == "destroyed"   ? SdkState::kDestroyed
                                       : state == "not_ready" ? SdkState::kNotReady
                                                              : SdkState::kReady;
            const Client client(sdk_state, data, evaluator, {}, 0);
            CallResult ran = RunCall(client, call);
            result = std::move(ran.result);
            logs = std::move(ran.logs);
            impressions = std::move(ran.impressions);
        }
        const Json actual{
            {"result", std::move(result)}, {"logs", LogsJson(logs)}, {"impressions", ImpressionsJson(impressions)}};
        out.push_back(CaseResult{StringMember(c, "id"), Member(c, "expected"), actual});
    }
    return out;
}

}  // namespace split_conformance
