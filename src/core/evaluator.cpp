#include "core/evaluator.hpp"

#include <algorithm>
#include <exception>

#include "core/hash.hpp"
#include "core/labels.hpp"

namespace split::core {

namespace {

// Internal failure that turns into the "exception" label, like an exception in Python.
struct Fault {};

const std::string& ControlString() {
    static const std::string control(labels::kControl);
    return control;
}

bool Contains(const std::vector<std::string>& list, const std::string& value) {
    return std::find(list.begin(), list.end(), value) != list.end();
}

}  // namespace

struct LocalEvaluator::Ctx {
    const EvaluationData& data;
    std::string_view key;
    std::string_view bucketing;
    const Json* attrs;
    std::uint32_t depth;
};

const std::string& TreatmentForPartitions(std::string_view key, std::int64_t seed,
                                          const std::vector<Partition>& partitions, HashAlgorithm algo) {
    if (partitions.empty()) return ControlString();
    if (partitions.size() == 1 && partitions[0].size == 100.0) return partitions[0].treatment;
    const double b = static_cast<double>(Bucket(key, seed, algo));
    double covered = 0.0;
    for (const auto& p : partitions) {
        covered += p.size;
        if (covered >= b) return p.treatment;
    }
    return ControlString();
}

EvaluationResult Evaluator::ControlResult(std::string_view flag, std::optional<std::string> label,
                                          EvaluationError error) const {
    auto [treatment, config, resolved] = fallback().Resolve(flag, label);
    EvaluationResult r;
    r.treatment = std::move(treatment);
    r.config = std::move(config);
    r.label = std::move(resolved);
    r.error = error;
    return r;
}

EvaluationResult LocalEvaluator::Evaluate(const EvaluationData& data, std::string_view key,
                                          std::optional<std::string_view> bucketing_key, std::string_view flag,
                                          const Json* attributes) const noexcept {
    try {
        std::string cause;
        try {
            return Eval(data, key, bucketing_key, flag, attributes, 0);
        } catch (const Fault&) {
            cause = "the flag definition is malformed or nested too deeply";
        } catch (const std::exception& e) {
            // Bounded: the message is logged, and a message built from data could be long.
            constexpr std::size_t kMaxCause = 200;
            cause = std::string(e.what()).substr(0, kMaxCause);
        } catch (...) {
            cause = "unknown error";
        }
        // The caller logs the cause and counts the exception in telemetry.
        EvaluationResult r = ControlResult(flag, std::string(labels::kException), EvaluationError::kException);
        r.exception = std::move(cause);
        return r;
    } catch (...) {
        EvaluationResult r;
        r.treatment = labels::kControl;
        r.label = labels::kException;
        r.error = EvaluationError::kException;
        return r;
    }
}

EvaluationResult LocalEvaluator::Eval(const EvaluationData& data, std::string_view key,
                                      std::optional<std::string_view> bucketing, std::string_view name,
                                      const Json* attrs, std::uint32_t depth, bool apply_fallback) const {
    if (depth > kMaxDepth) throw Fault{};
    const Flag* flag = data.flag(name);
    if (flag == nullptr) {
        if (apply_fallback) {
            return ControlResult(name, std::string(labels::kSplitNotFound), EvaluationError::kFlagNotFound);
        }
        EvaluationResult result;
        result.treatment = ControlString();
        result.label = std::string(labels::kSplitNotFound);
        result.error = EvaluationError::kFlagNotFound;
        return result;
    }
    std::optional<std::string> label = std::string();
    const std::string* treatment = &ControlString();
    if (flag->killed) {
        label = labels::kKilled;
        treatment = &flag->default_treatment;
    } else {
        for (const auto& pre : flag->prerequisites) {
            const auto r = Eval(data, key, bucketing, pre.flag, attrs, depth + 1, false);
            if (!Contains(pre.treatments, r.treatment)) {
                label = labels::kPrerequisitesNotMet;
                treatment = &flag->default_treatment;
                break;
            }
        }
        if (*treatment == labels::kControl) {
            auto [t, l] = TreatmentForFlag(data, *flag, key, bucketing, attrs, depth);
            treatment = t;
            label = std::move(l);
        }
    }
    EvaluationResult result;
    result.treatment = *treatment;
    result.label = std::move(label);
    result.change_number = flag->change_number;
    result.impressions_disabled = flag->impressions_disabled;
    if (result.treatment == labels::kControl && apply_fallback) {
        auto [t, c, l] = fallback().Resolve(name, result.label);
        result.treatment = std::move(t);
        result.config = std::move(c);
        result.label = std::move(l);
    } else if (const auto* cfg = flag->ConfigFor(result.treatment)) {
        result.config = *cfg;
    }
    return result;
}

std::pair<const std::string*, std::optional<std::string>> LocalEvaluator::TreatmentForFlag(
    const EvaluationData& data, const Flag& flag, std::string_view key, std::optional<std::string_view> bucketing,
    const Json* attrs, std::uint32_t depth) const {
    const std::string_view b = bucketing.value_or(key);
    const Ctx ctx{data, key, b, attrs, depth};
    bool rollout = false;
    for (const auto& condition : flag.conditions) {
        if (!rollout && condition.condition_type == ConditionType::kRollout) {
            if (flag.traffic_allocation < 100.0) {
                if (!flag.traffic_allocation_seed) throw Fault{};
                if (static_cast<double>(Bucket(b, *flag.traffic_allocation_seed, flag.algo)) >
                    flag.traffic_allocation) {
                    return {&flag.default_treatment, std::string(labels::kNotInSplit)};
                }
            }
            rollout = true;
        }
        if (ConditionMatches(ctx, condition)) {
            return {&TreatmentForPartitions(b, flag.seed, condition.partitions, flag.algo), condition.label};
        }
    }
    return {&flag.default_treatment, std::string(labels::kNoConditionMatched)};
}

bool LocalEvaluator::ConditionMatches(const Ctx& ctx, const Condition& condition) const {
    for (const auto& m : condition.matchers) {
        if (!MatcherMatches(ctx, m)) return false;
    }
    return true;
}

namespace {

// True for a numeric or between rule that follows the browser attribute rules.
bool ReadsNumbersAsBrowser(const Matcher& m) {
    if (const auto* n = std::get_if<kind::Numeric>(&m.kind)) return n->rules == AttributeRules::kBrowser;
    if (const auto* b = std::get_if<kind::Between>(&m.kind)) return b->rules == AttributeRules::kBrowser;
    return false;
}

// What a matcher evaluates: the matching key, or the attribute it selects. nullopt when it selects an attribute
// that is missing, null, or absent because the request carries no attributes object.
std::optional<MatchValue> InputFor(const Matcher& m, std::string_view key, const Json* attrs) {
    if (!m.attribute) return MatchValue::OfKey(key);
    if (attrs == nullptr || !attrs->is_object()) return std::nullopt;
    const auto it = attrs->find(*m.attribute);
    if (it == attrs->end() || it->is_null()) return std::nullopt;
    // A number that is not finite is an invalid value for a browser numeric rule, not a missing attribute: the
    // rule does not match and negation inverts that, as in the JavaScript browser SDK and the Dart SDK. For every
    // other rule it is treated as missing.
    if (it->is_number_float() && !std::isfinite(it->get<double>()) && !ReadsNumbersAsBrowser(m)) return std::nullopt;
    return MatchValue::OfAttribute(*it);
}

}  // namespace

bool LocalEvaluator::MatcherMatches(const Ctx& ctx, const Matcher& m) const {
    const std::optional<MatchValue> input = InputFor(m, ctx.key, ctx.attrs);
    // A rule on an attribute the request does not carry is false, negated or not (Harness Developer Hub,
    // "Missing attribute values"; the Dart and Java SDKs). Negation inverts only a rule that could be
    // evaluated, so "is not in list" is not true for a user who has no such attribute. Without negation a
    // missing attribute already matches nothing below. A value of the wrong type is not a missing one: it
    // matches nothing and negation inverts that, as in the Dart and Java SDKs.
    if (m.negate && m.attribute && !input) return false;
    bool matched = false;
    if (std::holds_alternative<kind::AllKeys>(m.kind)) {
        matched = true;
    } else if (const auto* s = std::get_if<kind::InSegment>(&m.kind)) {
        matched = input.has_value() && ctx.data.SegmentContains(s->segment, ctx.key);
    } else if (const auto* large_segment = std::get_if<kind::InLargeSegment>(&m.kind)) {
        // The attribute first, as for IN_SEGMENT: a rule on a missing attribute is false without asking the
        // segment, so a backend with no large segments (server-side) reaches the default treatment.
        matched = input.has_value() && ctx.data.LargeSegmentContains(large_segment->segment, ctx.key);
    } else if (const auto* d = std::get_if<kind::Dependency>(&m.kind)) {
        const auto r = Eval(ctx.data, ctx.key, ctx.bucketing, d->flag, ctx.attrs, ctx.depth + 1, false);
        matched = Contains(d->treatments, r.treatment);
    } else if (const auto* rbs = std::get_if<kind::InRuleBasedSegment>(&m.kind)) {
        matched = in_rule_based_segment(ctx, rbs->segment, ctx.depth + 1);
    } else if (input) {
        const auto r = MatchInput(m.kind, *input);
        if (!r) throw Fault{};
        matched = *r;
    }
    return m.negate != matched;
}

// Python RuleBasedSegmentMatcher._match. A missing definition is an internal error there.
bool LocalEvaluator::in_rule_based_segment(const Ctx& ctx, const std::string& name, std::uint32_t depth) const {
    if (depth > kMaxDepth) throw Fault{};
    const RuleBasedSegment* segment = ctx.data.rule_based_segment(name);
    if (segment == nullptr) throw Fault{};
    if (segment->excluded_keys.count(std::string(ctx.key)) > 0) return false;
    if (ExcludedBySegments(ctx, segment->excluded_segments, depth)) return false;
    return AnyConditionMatches(ctx, segment->conditions, depth);
}

bool LocalEvaluator::AnyConditionMatches(const Ctx& ctx, const std::vector<Condition>& conditions,
                                         std::uint32_t depth) const {
    const Ctx inner{ctx.data, ctx.key, ctx.bucketing, ctx.attrs, depth};
    for (const auto& c : conditions) {
        if (ConditionMatches(inner, c)) return true;
    }
    return false;
}

// True when the key is in one of the excluded segments. A nested rule-based segment counts when the
// key is a member of it (as in the JavaScript and Dart SDKs).
bool LocalEvaluator::ExcludedBySegments(const Ctx& ctx, const std::vector<ExcludedSegment>& excluded,
                                        std::uint32_t depth) const {
    if (depth > kMaxDepth) throw Fault{};
    for (const auto& segment : excluded) {
        if (segment.kind == ExcludedSegmentType::kStandard) {
            if (ctx.data.SegmentContains(segment.name, ctx.key)) return true;
            continue;
        }
        if (segment.kind == ExcludedSegmentType::kLarge) {
            if (ctx.data.HasLargeSegments() && ctx.data.LargeSegmentContains(segment.name, ctx.key)) return true;
            continue;
        }
        // Being in the nested segment's excluded keys only means "not in the nested segment": keep
        // scanning, a later excluded segment can still exclude the key.
        if (in_rule_based_segment(ctx, segment.name, depth + 1)) return true;
    }
    return false;
}

}  // namespace split::core
