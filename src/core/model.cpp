#include "core/model.hpp"

#include "core/error.hpp"
#include "core/labels.hpp"

namespace split::core {

namespace {

void ValidateStrings(const Json& list, const char* name) {
    field::RequireArray(list, name);
    for (const auto& v : list) field::AsString(v, name);
}

void ValidateCondition(const Json& raw) {
    field::RequireObject(raw, "condition");
    field::OptionalString(raw, "conditionType");
    field::OptionalString(raw, "label");
    const Json& group = field::Required(raw, "matcherGroup");
    field::RequireObject(group, "matcherGroup");
    field::AsString(field::Required(group, "combiner"), "combiner");
    const Json& matchers = field::Required(group, "matchers");
    field::RequireArray(matchers, "matchers");
    for (const auto& m : matchers) ValidateMatcherDto(m);
    if (const Json* parts = field::Optional(raw, "partitions")) {
        field::RequireArray(*parts, "partitions");
        for (const auto& p : *parts) {
            field::AsString(field::Required(p, "treatment"), "treatment");
            field::AsF64(field::Required(p, "size"), "size");
        }
    }
}

const Json& ValidateConditions(const Json& raw) {
    const Json& conditions = field::Required(raw, "conditions");
    field::RequireArray(conditions, "conditions");
    for (const auto& c : conditions) ValidateCondition(c);
    return conditions;
}

Condition UnsupportedTemplate() {
    Condition c;
    c.condition_type = ConditionType::kRollout;
    c.matchers.push_back(Matcher{false, std::nullopt, kind::AllKeys{}});
    c.partitions.push_back(Partition{labels::kControl, 100.0});
    c.label = labels::kUnsupportedMatcher;
    return c;
}

std::optional<Condition> CompileCondition(const Json& raw, const std::optional<StringSet>& accepted,
                                          AttributeRules rules) {
    Condition out;
    if (const Json* parts = field::Optional(raw, "partitions")) {
        for (const auto& p : *parts) {
            const double size = p.at("size").get<double>();
            if (!(size >= 0.0 && size <= 100.0)) throw ParseError("partition size must be between 0 and 100");
            out.partitions.push_back(Partition{p.at("treatment").get<std::string>(), size});
        }
    }
    const Json& group = raw.at("matcherGroup");
    for (const auto& m : group.at("matchers")) {
        if (accepted && accepted->count(m.at("matcherType").get<std::string>()) == 0) return std::nullopt;
        auto compiled = CompileMatcher(m, rules);
        if (!compiled) return std::nullopt;
        out.matchers.push_back(std::move(*compiled));
    }
    const std::string combiner = group.at("combiner").get<std::string>();
    if (combiner != "AND") throw ParseError("invalid combiner " + combiner);
    const auto type = field::OptionalString(raw, "conditionType");
    if (!type || *type == "WHITELIST")
        out.condition_type = ConditionType::kWhitelist;
    else if (*type == "ROLLOUT")
        out.condition_type = ConditionType::kRollout;
    else
        throw ParseError("invalid conditionType " + *type);
    out.label = field::OptionalString(raw, "label");
    return out;
}

// Compiles conditions; any unsupported matcher replaces all of them with the template.
std::vector<Condition> CompileConditions(const Json& raw, const std::optional<StringSet>& accepted,
                                         AttributeRules rules, bool& unsupported) {
    std::vector<Condition> out;
    out.reserve(raw.size());
    for (const auto& c : raw) {
        auto compiled = CompileCondition(c, accepted, rules);
        if (!compiled) {
            unsupported = true;
            std::vector<Condition> only;
            only.push_back(UnsupportedTemplate());
            return only;
        }
        out.push_back(std::move(*compiled));
    }
    unsupported = false;
    return out;
}

Status StatusFrom(const std::string& raw) { return raw == "ACTIVE" ? Status::kActive : Status::kArchived; }

std::string RequiredString(const Json& raw, const char* name) {
    return field::AsString(field::Required(raw, name), name);
}

Json ParseText(std::string_view text) {
    try {
        return Json::parse(text.begin(), text.end());
    } catch (const Json::exception& e) {
        throw ParseError(e.what());
    }
}

}  // namespace

Flag Flag::FromJson(const Json& raw, const ParseOptions& options) {
    try {
        field::RequireObject(raw, "flag");
        Flag f;
        f.name = RequiredString(raw, "name");
        f.seed = field::AsI64(field::Required(raw, "seed"), "seed");
        f.killed = field::AsBool(field::Required(raw, "killed"), "killed");
        f.default_treatment = RequiredString(raw, "defaultTreatment");
        f.traffic_type_name = RequiredString(raw, "trafficTypeName");
        f.status = StatusFrom(RequiredString(raw, "status"));
        f.change_number = field::AsI64(field::Required(raw, "changeNumber"), "changeNumber");
        const Json& conditions = ValidateConditions(raw);
        const auto algo = field::OptionalI64(raw, "algo");
        const auto allocation = field::OptionalF64(raw, "trafficAllocation");
        f.traffic_allocation_seed = field::OptionalI64(raw, "trafficAllocationSeed");
        if (const Json* cfg = field::Optional(raw, "configurations")) {
            field::RequireObject(*cfg, "configurations");
            for (auto it = cfg->begin(); it != cfg->end(); ++it) {
                std::optional<std::string> value;
                if (!it->is_null()) value = field::AsString(*it, "configurations");
                f.configurations.emplace(it.key(), std::move(value));
            }
        }
        if (const Json* sets = field::Optional(raw, "sets")) {
            ValidateStrings(*sets, "sets");
            for (const auto& s : *sets) f.sets.insert(s.get<std::string>());
        }
        f.impressions_disabled = field::OptionalBool(raw, "impressionsDisabled").value_or(false);
        if (const Json* pre = field::Optional(raw, "prerequisites")) {
            field::RequireArray(*pre, "prerequisites");
            for (const auto& p : *pre) {
                const std::string n = RequiredString(p, "n");
                const Json& ts = field::Required(p, "ts");
                ValidateStrings(ts, "ts");
                f.prerequisites.push_back(Prerequisite{n, ts.get<std::vector<std::string>>()});
            }
        }
        f.conditions =
            CompileConditions(conditions, options.flag_matchers, options.attribute_rules, f.unsupported_matcher);
        f.algo = HashAlgorithmFromRaw(algo);
        f.traffic_allocation = allocation && *allocation >= 0.0 && *allocation <= 100.0 ? *allocation : 100.0;
        return f;
    } catch (const Json::exception& e) {
        throw ParseError(e.what());
    }
}

Flag Flag::Parse(std::string_view text, const ParseOptions& options) { return FromJson(ParseText(text), options); }

const std::optional<std::string>* Flag::ConfigFor(const std::string& treatment) const {
    const auto it = configurations.find(treatment);
    return it == configurations.end() ? nullptr : &it->second;
}

RuleBasedSegment RuleBasedSegment::FromJson(const Json& raw, const ParseOptions& options) {
    try {
        field::RequireObject(raw, "rule-based segment");
        RuleBasedSegment s;
        s.name = RequiredString(raw, "name");
        s.traffic_type_name = RequiredString(raw, "trafficTypeName");
        s.change_number = field::AsI64(field::Required(raw, "changeNumber"), "changeNumber");
        s.status = StatusFrom(RequiredString(raw, "status"));
        const Json& conditions = ValidateConditions(raw);
        if (const Json* ex = field::Optional(raw, "excluded")) {
            field::RequireObject(*ex, "excluded");
            if (const Json* keys = field::Optional(*ex, "keys")) {
                ValidateStrings(*keys, "keys");
                for (const auto& k : *keys) s.excluded_keys.insert(k.get<std::string>());
            }
            if (const Json* segs = field::Optional(*ex, "segments")) {
                field::RequireArray(*segs, "segments");
                for (const auto& seg : *segs) {
                    ExcludedSegment e;
                    e.name = RequiredString(seg, "name");
                    const auto type = field::OptionalString(seg, "type");
                    // Any other type stays a standard segment, as before.
                    e.kind = !type                   ? ExcludedSegmentType::kStandard
                             : *type == "rule-based" ? ExcludedSegmentType::kRuleBased
                             : *type == "large"      ? ExcludedSegmentType::kLarge
                                                     : ExcludedSegmentType::kStandard;
                    s.excluded_segments.push_back(std::move(e));
                }
            }
        }
        s.conditions = CompileConditions(conditions, options.rule_based_segment_matchers, options.attribute_rules,
                                         s.unsupported_matcher);
        return s;
    } catch (const Json::exception& e) {
        throw ParseError(e.what());
    }
}

RuleBasedSegment RuleBasedSegment::Parse(std::string_view text, const ParseOptions& options) {
    return FromJson(ParseText(text), options);
}

}  // namespace split::core
