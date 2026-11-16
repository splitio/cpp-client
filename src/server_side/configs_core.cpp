#include "server_side/configs_core.hpp"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <limits>

#include "core/error.hpp"
#include "core/matcher.hpp"
#include "core/pycompat.hpp"

namespace split::core::configs {

namespace {

constexpr const char* kAllKeys = "ALL_KEYS";
constexpr const char* kDefaultRule = "default rule";

bool IsSegmentMatcher(const std::string& type) {
    return type == "IN_SEGMENT" || type == "IN_RULE_BASED_SEGMENT" || type == "IN_LARGE_SEGMENT";
}

// Every matcher this SDK implements except those that read segment data, which Configs do not
// synchronize yet. A config using one evaluates to control instead of guessing membership.
const StringSet& AcceptedMatchers() {
    static const StringSet accepted = [] {
        StringSet out;
        for (const char* type : kMatcherTypes) {
            if (!IsSegmentMatcher(type)) out.insert(type);
        }
        return out;
    }();
    return accepted;
}

// The member `name` of an object when present and not null.
const Json* Member(const Json& object, const char* name) {
    if (!object.is_object()) return nullptr;
    const auto it = object.find(name);
    return it == object.end() || it->is_null() ? nullptr : &*it;
}

std::string TextOr(const Json& object, const char* name, const std::string& fallback) {
    const Json* value = Member(object, name);
    return value && value->is_string() && !value->get_ref<const std::string&>().empty() ? value->get<std::string>()
                                                                                        : fallback;
}

std::int64_t IntegerOr(const Json& object, const char* name, std::int64_t fallback) {
    const Json* value = Member(object, name);
    if (value == nullptr) return fallback;
    if (value->is_number_integer()) return value->get<std::int64_t>();
    if (value->is_number_float()) return TruncateToInt64(value->get<double>());
    return fallback;
}

bool BoolOr(const Json& object, const char* name, bool fallback) {
    const Json* value = Member(object, name);
    return value && value->is_boolean() ? value->get<bool>() : fallback;
}

const Json& RequireMember(const Json& data, const char* name, const char* type) {
    const Json* value = Member(data, name);
    if (value == nullptr) throw ParseError(std::string(type) + " matcher requires data." + name);
    return *value;
}

const Json& RequireNumber(const Json& data, const char* name, const char* type) {
    const Json& value = RequireMember(data, name, type);
    if (!value.is_number()) throw ParseError(std::string(type) + " matcher data." + name + " must be a number");
    return value;
}

std::string RequireText(const Json& data, const char* name, const char* type) {
    const Json& value = RequireMember(data, name, type);
    if (!value.is_string()) throw ParseError(std::string(type) + " matcher data." + name + " must be a string");
    return value.get<std::string>();
}

// `values` (Configs) or `strings` (definitions), keeping only the strings.
Json StringList(const Json& data) {
    Json out = Json::array();
    const Json* list = Member(data, "values");
    if (list == nullptr) list = Member(data, "strings");
    if (list == nullptr || !list->is_array()) return out;
    for (const auto& item : *list) {
        if (item.is_string()) out.push_back(item);
    }
    return out;
}

bool IsListMatcher(const std::string& type) {
    return type == "WHITELIST" || type == "STARTS_WITH" || type == "ENDS_WITH" || type == "CONTAINS_STRING" ||
           type == "EQUAL_TO_SET" || type == "CONTAINS_ANY_OF_SET" || type == "CONTAINS_ALL_OF_SET" ||
           type == "PART_OF_SET" || type == "IN_LIST_SEMVER";
}

bool IsUnaryMatcher(const std::string& type) {
    return type == "EQUAL_TO" || type == "GREATER_THAN_OR_EQUAL_TO" || type == "LESS_THAN_OR_EQUAL_TO";
}

bool IsStringMatcher(const std::string& type) {
    return type == "MATCHES_STRING" || type == "EQUAL_TO_SEMVER" || type == "GREATER_THAN_OR_EQUAL_TO_SEMVER" ||
           type == "LESS_THAN_OR_EQUAL_TO_SEMVER";
}

// The matcher's payload in the field the definition format uses for its type.
void AddMatcherData(Json& out, const std::string& type, const Json& data) {
    const char* name = type.c_str();
    if (IsListMatcher(type)) {
        out["whitelistMatcherData"] = {{"whitelist", StringList(data)}};
    } else if (IsUnaryMatcher(type)) {
        // The throwing lookups run before the braced list is built: GCC 11 leaks the elements already
        // constructed when one of the later ones throws.
        const Json value = RequireNumber(data, "value", name);
        out["unaryNumericMatcherData"] = {{"dataType", TextOr(data, "type", "NUMBER")}, {"value", value}};
    } else if (type == "BETWEEN") {
        const Json start = RequireNumber(data, "value1", name);
        const Json end = RequireNumber(data, "value2", name);
        out["betweenMatcherData"] = {{"dataType", TextOr(data, "type", "NUMBER")}, {"start", start}, {"end", end}};
    } else if (IsStringMatcher(type)) {
        out["stringMatcherData"] = RequireText(data, "value", name);
    } else if (type == "BETWEEN_SEMVER") {
        const std::string start = RequireText(data, "value1", name);
        const std::string end = RequireText(data, "value2", name);
        out["betweenStringMatcherData"] = {{"start", start}, {"end", end}};
    } else if (type == "EQUAL_TO_BOOLEAN") {
        out["booleanMatcherData"] = RequireMember(data, "value", name);
    } else if (type == "IN_SEGMENT" || type == "IN_RULE_BASED_SEGMENT") {
        const Json* segment = Member(data, "value");
        if (segment == nullptr) segment = Member(data, "segment");
        if (segment != nullptr && segment->is_string())
            out["userDefinedSegmentMatcherData"] = {{"segmentName", *segment}};
    }
}

Json ConvertMatcher(const Json& matcher) {
    if (!matcher.is_object()) throw ParseError("a matcher must be an object");
    const std::string type = TextOr(matcher, "type", "");
    if (type.empty()) throw ParseError("a matcher has no type");
    const Json* attribute = Member(matcher, "attribute");
    const bool has_attribute = attribute != nullptr && attribute->is_string();
    Json out = {{"matcherType", type}, {"negate", BoolOr(matcher, "negate", false)}};
    if (has_attribute) out["keySelector"] = {{"trafficType", "user"}, {"attribute", *attribute}};
    if (type == kAllKeys && has_attribute) {
        // ALL_KEYS ignores the attribute; with one it must still require the attribute to exist.
        out["matcherType"] = "MATCHES_STRING";
        out["stringMatcherData"] = ".*";
        return out;
    }
    static const Json no_data = Json::object();
    const Json* data = Member(matcher, "data");
    AddMatcherData(out, type, data != nullptr ? *data : no_data);
    return out;
}

Json ConvertPartitions(const Json& condition) {
    Json out = Json::array();
    const Json* partitions = Member(condition, "partitions");
    if (partitions == nullptr || !partitions->is_array()) return out;
    double total = 0;
    for (const auto& partition : *partitions) {
        const Json* size = Member(partition, "size");
        if (size == nullptr || !size->is_number()) throw ParseError("a partition has no size");
        total += size->get<double>();
        out.push_back({{"treatment", TextOr(partition, "variant", "")}, {"size", *size}});
    }
    if (total > 100.0) throw ParseError("partition sizes exceed 100");
    return out;
}

Json ConvertCondition(const Json& condition) {
    const Json* matchers = Member(condition, "matchers");
    if (matchers == nullptr || !matchers->is_array() || matchers->empty()) {
        throw ParseError("a condition must have at least one matcher");
    }
    Json converted = Json::array();
    for (const auto& matcher : *matchers) converted.push_back(ConvertMatcher(matcher));
    // Built before the braced list: GCC 11 leaks list elements when a later one throws.
    const Json partitions = ConvertPartitions(condition);
    Json out = {{"conditionType", TextOr(condition, "type", "ROLLOUT")},
                {"matcherGroup", {{"combiner", TextOr(condition, "combiner", "AND")}, {"matchers", converted}}},
                {"partitions", partitions}};
    if (const Json* label = Member(condition, "label"); label && label->is_string()) out["label"] = *label;
    return out;
}

// The variants as `{name: JSON text}`, the form flags use for treatment configurations.
Json ConvertVariants(const Json& config) {
    Json out = Json::object();
    const Json* variants = Member(config, "variants");
    if (variants == nullptr) return out;
    if (!variants->is_object()) throw ParseError("variants must be an object");
    for (auto it = variants->begin(); it != variants->end(); ++it) {
        if (it.key().empty()) throw ParseError("a variant has no name");
        out[it.key()] = it->is_null() ? std::string("{}") : it->dump();
    }
    return out;
}

Json AlwaysMatchingCondition(const std::string& variant) {
    return {{"conditionType", "ROLLOUT"},
            {"matcherGroup",
             {{"combiner", "AND"}, {"matchers", Json::array({{{"matcherType", kAllKeys}, {"negate", false}}})}}},
            {"partitions", Json::array({{{"treatment", variant}, {"size", 100}}})},
            {"label", kDefaultRule}};
}

// No targeting rules: the default variant for everyone.
void FillUntargeted(Json& flag, const Json& config, const Json& variants) {
    std::string variant = TextOr(config, "default", "");
    if (variant.empty() && !variants.empty()) variant = variants.begin().key();
    const std::int64_t change_number = flag["changeNumber"].get<std::int64_t>();
    flag["defaultTreatment"] = variant;
    flag["seed"] = change_number;
    flag["trafficAllocation"] = 100;
    flag["trafficAllocationSeed"] = change_number;
    flag["conditions"] = Json::array({AlwaysMatchingCondition(variant)});
}

// A variant that the targeting rules name but `variants` does not define has the empty config.
void AddMissingVariants(Json& configurations, const Json& flag) {
    const auto add = [&](const std::string& name) {
        if (!configurations.contains(name)) configurations[name] = "{}";
    };
    add(flag["defaultTreatment"].get<std::string>());
    for (const auto& condition : flag["conditions"]) {
        for (const auto& partition : condition["partitions"]) add(partition["treatment"].get<std::string>());
    }
}

void FillTargeted(Json& flag, const Json& targeting, const Json& variants) {
    const std::int64_t seed = IntegerOr(targeting, "seed", 0);
    const std::int64_t allocation = IntegerOr(targeting, "trafficAllocation", 0);
    const std::int64_t allocation_seed = IntegerOr(targeting, "trafficAllocationSeed", 0);
    flag["seed"] = seed;
    flag["defaultTreatment"] = TextOr(targeting, "default", "");
    flag["trafficAllocation"] = allocation == 0 ? 100 : allocation;
    flag["trafficAllocationSeed"] = allocation_seed == 0 ? seed : allocation_seed;
    Json conditions = Json::array();
    for (const auto& condition : *Member(targeting, "conditions")) conditions.push_back(ConvertCondition(condition));
    flag["conditions"] = std::move(conditions);
    if (const Json* prerequisites = Member(targeting, "prerequisites"); prerequisites && prerequisites->is_array()) {
        flag["prerequisites"] = *prerequisites;
    }
    if (variants.empty()) AddMissingVariants(flag["configurations"], flag);
}

bool HasConditions(const Json& targeting) {
    const Json* conditions = Member(targeting, "conditions");
    return conditions != nullptr && conditions->is_array() && !conditions->empty();
}

Json FlagJson(const Json& config, const std::string& name) {
    Json flag = {{"name", name},
                 {"killed", false},
                 {"trafficTypeName", "user"},
                 {"algo", 2},
                 {"status", TextOr(config, "status", "ACTIVE") == "ARCHIVED" ? "ARCHIVED" : "ACTIVE"},
                 {"changeNumber", IntegerOr(config, "changeNumber", 0)}};
    flag["configurations"] = ConvertVariants(config);
    if (const Json* sets = Member(config, "sets"); sets && sets->is_array()) flag["sets"] = *sets;
    const Json* targeting = Member(config, "targeting");
    if (targeting != nullptr && HasConditions(*targeting)) {
        FillTargeted(flag, *targeting, flag["configurations"]);
    } else {
        FillUntargeted(flag, config, flag["configurations"]);
    }
    return flag;
}

}  // namespace

Changes ParseChanges(std::string_view body) {
    Json doc;
    try {
        doc = Json::parse(body.begin(), body.end());
    } catch (const Json::exception& e) {
        throw ParseError(std::string("invalid configs body: ") + e.what());
    }
    if (!doc.is_object()) throw ParseError("invalid configs body: not an object");
    Changes out;
    const Json* configs = Member(doc, "configs");
    if (configs == nullptr) return out;
    if (!configs->is_object()) throw ParseError("invalid configs body: `configs` is not an object");
    out.since = IntegerOr(*configs, "since", -1);
    // Zero is never a real cursor; treat it as "never synced" so the next poll starts over.
    const std::int64_t till = IntegerOr(*configs, "till", -1);
    out.till = till == 0 ? -1 : till;
    if (const Json* updated = Member(*configs, "updated")) {
        if (!updated->is_array()) throw ParseError("invalid configs body: `updated` is not an array");
        out.updated.assign(updated->begin(), updated->end());
    }
    if (const Json* removed = Member(*configs, "removed")) {
        if (!removed->is_array()) throw ParseError("invalid configs body: `removed` is not an array");
        for (const auto& name : *removed) {
            if (name.is_string() && !name.get_ref<const std::string&>().empty()) out.removed.push_back(name);
        }
    }
    return out;
}

Flag ToFlag(const Json& config) {
    if (!config.is_object()) throw ParseError("a config must be an object");
    const std::string name = TextOr(config, "identifier", "");
    if (name.empty()) throw ParseError("a config has no identifier");
    try {
        Json flag = FlagJson(config, name);
        if (flag["defaultTreatment"].get<std::string>().empty())
            throw ParseError("config " + name + " has no default variant");
        ParseOptions options;
        options.flag_matchers = AcceptedMatchers();
        Flag out = Flag::FromJson(flag, options);
        out.config_type = TextOr(config, "type", kTypeStandard);
        if (out.config_type == kTypeAi) out.config_subtype = TextOr(config, "subtype", kSubtypeLlmCall);
        return out;
    } catch (const Json::exception& e) {
        throw ParseError("config " + name + ": " + e.what());
    }
}

Flag RemovedFlag(const std::string& name, std::int64_t change_number) {
    Flag flag;
    flag.name = name;
    flag.status = Status::kArchived;
    flag.change_number = change_number;
    return flag;
}

const char* EntityTypeOf(const Flag& flag) noexcept {
    return flag.config_type == kTypeAi ? kEntityAiConfig : kEntityConfig;
}

bool IsLlmCall(const Flag& flag) noexcept {
    return flag.config_type == kTypeAi && flag.config_subtype == kSubtypeLlmCall;
}

namespace {

std::string TextField(const Json& value, const char* name) {
    const Json* field = Member(value, name);
    return field && field->is_string() ? field->get<std::string>() : std::string();
}

std::optional<double> ParseDouble(const std::string& text) {
    if (text.empty()) return std::nullopt;
    errno = 0;
    char* end = nullptr;
    const double parsed = std::strtod(text.c_str(), &end);
    if (errno != 0 || end != text.c_str() + text.size() || !std::isfinite(parsed)) return std::nullopt;
    return parsed;
}

// A JSON number, or a string holding one.
std::optional<double> NumberField(const Json& value, const char* name) {
    const Json* field = Member(value, name);
    if (field == nullptr) return std::nullopt;
    if (field->is_number()) return field->get<double>();
    if (field->is_string()) return ParseDouble(field->get<std::string>());
    return std::nullopt;
}

// A whole number (a float without a fraction counts), or a string holding one.
std::optional<std::int64_t> IntegerField(const Json& value, const char* name) {
    const Json* field = Member(value, name);
    if (field != nullptr && field->is_number_integer()) return field->get<std::int64_t>();
    const auto number = NumberField(value, name);
    constexpr double kLimit = 9.0e15;  // exactly representable, far above any token count
    if (!number || std::floor(*number) != *number || std::fabs(*number) > kLimit) return std::nullopt;
    return static_cast<std::int64_t>(*number);
}

}  // namespace

LlmCall ParseLlmCall(const Json& value) {
    LlmCall out;
    out.provider = TextField(value, "provider");
    out.model = TextField(value, "model");
    out.system_prompt = TextField(value, "system_prompt");
    out.user_prompt = TextField(value, "user_prompt");
    out.temperature = NumberField(value, "temperature");
    out.top_p = NumberField(value, "top_p");
    out.max_tokens = IntegerField(value, "max_tokens");
    return out;
}

}  // namespace split::core::configs
