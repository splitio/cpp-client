#ifndef SPLIT_CORE_MODEL_HPP_
#define SPLIT_CORE_MODEL_HPP_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/hash.hpp"
#include "core/json.hpp"
#include "core/matcher.hpp"

namespace split::core {

enum class Status { kActive, kArchived };
enum class ConditionType { kWhitelist, kRollout };

struct Partition {
    std::string treatment;
    double size = 0;
};

struct Condition {
    ConditionType condition_type = ConditionType::kWhitelist;
    std::vector<Matcher> matchers;
    std::vector<Partition> partitions;
    std::optional<std::string> label;
};

struct Prerequisite {
    std::string flag;
    std::vector<std::string> treatments;
};

// Which matcher types are accepted. nullopt accepts every type this SDK implements, as the
// Python SDK does; a list makes anything else behave like an unsupported matcher.
struct ParseOptions {
    std::optional<StringSet> flag_matchers;
    std::optional<StringSet> rule_based_segment_matchers;
    // How numeric and date rules read attributes. The server rules are the default.
    AttributeRules attribute_rules = AttributeRules::kServer;
};

struct Flag {
    std::string name;
    std::int64_t seed = 0;
    bool killed = false;
    std::string default_treatment;
    std::string traffic_type_name;
    Status status = Status::kActive;
    std::int64_t change_number = 0;
    std::vector<Condition> conditions;
    HashAlgorithm algo = HashAlgorithm::kLegacy;
    double traffic_allocation = 100.0;
    std::optional<std::int64_t> traffic_allocation_seed;
    std::unordered_map<std::string, std::optional<std::string>> configurations;
    StringSet sets;
    bool impressions_disabled = false;
    std::vector<Prerequisite> prerequisites;
    // True when an unsupported matcher replaced the conditions with the fallback template.
    bool unsupported_matcher = false;
    // Harness Configs only (see core/configs.hpp): "standard" or "ai", and the kind of AI config.
    // Empty for feature flags.
    std::string config_type;
    std::string config_subtype;

    // Throw ParseError.
    static Flag FromJson(const Json& raw, const ParseOptions& options = {});
    static Flag Parse(std::string_view text, const ParseOptions& options = {});

    // Configuration string attached to a treatment, if any.
    const std::optional<std::string>* ConfigFor(const std::string& treatment) const;
};

enum class ExcludedSegmentType { kStandard, kRuleBased };

struct ExcludedSegment {
    std::string name;
    ExcludedSegmentType kind = ExcludedSegmentType::kStandard;
};

struct RuleBasedSegment {
    std::string name;
    std::string traffic_type_name;
    std::int64_t change_number = 0;
    Status status = Status::kActive;
    std::vector<Condition> conditions;
    StringSet excluded_keys;
    std::vector<ExcludedSegment> excluded_segments;
    bool unsupported_matcher = false;

    static RuleBasedSegment FromJson(const Json& raw, const ParseOptions& options = {});
    static RuleBasedSegment Parse(std::string_view text, const ParseOptions& options = {});
};

}  // namespace split::core

#endif
