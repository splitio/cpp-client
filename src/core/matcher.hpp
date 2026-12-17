#ifndef SPLIT_CORE_MATCHER_HPP_
#define SPLIT_CORE_MATCHER_HPP_

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <variant>
#include <vector>

#include "core/int128.hpp"
#include "core/json.hpp"
#include "core/regex.hpp"
#include "core/semver.hpp"

namespace split::core {

inline constexpr std::array<const char*, 24> kMatcherTypes = {"ALL_KEYS",
                                                              "IN_SEGMENT",
                                                              "WHITELIST",
                                                              "EQUAL_TO",
                                                              "GREATER_THAN_OR_EQUAL_TO",
                                                              "LESS_THAN_OR_EQUAL_TO",
                                                              "BETWEEN",
                                                              "EQUAL_TO_SET",
                                                              "PART_OF_SET",
                                                              "CONTAINS_ALL_OF_SET",
                                                              "CONTAINS_ANY_OF_SET",
                                                              "STARTS_WITH",
                                                              "ENDS_WITH",
                                                              "CONTAINS_STRING",
                                                              "IN_SPLIT_TREATMENT",
                                                              "EQUAL_TO_BOOLEAN",
                                                              "MATCHES_STRING",
                                                              "EQUAL_TO_SEMVER",
                                                              "GREATER_THAN_OR_EQUAL_TO_SEMVER",
                                                              "LESS_THAN_OR_EQUAL_TO_SEMVER",
                                                              "BETWEEN_SEMVER",
                                                              "IN_LIST_SEMVER",
                                                              "IN_RULE_BASED_SEGMENT",
                                                              "IN_LARGE_SEGMENT"};

// Numeric matcher operand: an integer or a float, compared exactly against integer input.
using Number = std::variant<Int128, double>;

// How numeric and date rules read the attribute values the application passes.
//  - kServer: the server-side SDKs (Python, Go, Rust). An attribute must be an integer, so a
//    decimal never matches, and a date attribute is epoch seconds. This is what the shared
//    conformance suite asks for.
//  - kBrowser: the JavaScript browser SDK and the Dart SDK. Any number is compared as a number
//    and a date attribute is epoch milliseconds, the same unit as the rule's own date.
enum class AttributeRules { kServer, kBrowser };

enum class NumericOp { kEqualTo, kGreaterThanOrEqual, kLessThanOrEqual };
enum class DataType { kNumber, kDatetime };
enum class SetOp { kEqualTo, kPartOf, kContainsAll, kContainsAny };
enum class StringOp { kStartsWith, kEndsWith, kContains };
enum class SemverOp { kEqualTo, kGreaterThanOrEqual, kLessThanOrEqual };

using StringSet = std::unordered_set<std::string>;

namespace kind {
struct AllKeys {};
struct InSegment {
    std::string segment;
};
struct InLargeSegment {
    std::string segment;
};
struct InRuleBasedSegment {
    std::string segment;
};
struct Whitelist {
    StringSet items;
};
struct Numeric {
    NumericOp op;
    DataType data_type;
    Number value;
    AttributeRules rules = AttributeRules::kServer;
};
struct Between {
    DataType data_type;
    Number start;
    Number end;
    AttributeRules rules = AttributeRules::kServer;
};
struct Set {
    SetOp op;
    StringSet items;
    AttributeRules rules = AttributeRules::kServer;
};
struct String {
    StringOp op;
    std::vector<std::string> items;
};
struct Dependency {
    std::string flag;
    std::vector<std::string> treatments;
};
struct Boolean {
    Json expected;
    AttributeRules rules = AttributeRules::kServer;
};
struct Regex {
    std::shared_ptr<const CompiledRegex> regex;
};
struct Semver {
    SemverOp op;
    std::optional<core::Semver> value;
};
struct BetweenSemver {
    std::optional<core::Semver> start;
    std::optional<core::Semver> end;
};
struct InListSemver {
    StringSet versions;
};
}  // namespace kind

using MatcherKind =
    std::variant<kind::AllKeys, kind::InSegment, kind::InRuleBasedSegment, kind::Whitelist, kind::Numeric,
                 kind::Between, kind::Set, kind::String, kind::Dependency, kind::Boolean, kind::Regex, kind::Semver,
                 kind::BetweenSemver, kind::InListSemver, kind::InLargeSegment>;

struct Matcher {
    bool negate = false;
    std::optional<std::string> attribute;
    MatcherKind kind;
};

// Checks the wire shape of a matcher (every field's type, whatever the matcher type), as
// deserializing it does in the reference SDK. Throws ParseError.
void ValidateMatcherDto(const Json& raw);

// Builds a matcher from a wire form that passed ValidateMatcherDto. nullopt for a matcher
// type this SDK does not support. Throws ParseError for a supported type with missing data.
std::optional<Matcher> CompileMatcher(const Json& raw, AttributeRules rules = AttributeRules::kServer);

// The value a matcher evaluates: the matching key, or an attribute value that is present and
// not null.
struct MatchValue {
    std::string_view key;
    const Json* attribute = nullptr;

    static MatchValue OfKey(std::string_view k) { return MatchValue{k, nullptr}; }
    static MatchValue OfAttribute(const Json& v) { return MatchValue{{}, &v}; }
};

// Evaluates a matcher that depends only on its input. nullopt for kinds that need evaluation
// context (all keys, segments, dependencies, rule-based segments).
std::optional<bool> MatchInput(const MatcherKind& kind, const MatchValue& input);

}  // namespace split::core

#endif
