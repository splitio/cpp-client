#ifndef SPLIT_CORE_EVALUATOR_HPP_
#define SPLIT_CORE_EVALUATOR_HPP_

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "core/fallback.hpp"
#include "core/json.hpp"
#include "core/model.hpp"

namespace split::core {

// Maximum nesting of dependencies, prerequisites and rule-based segments.
inline constexpr std::uint32_t kMaxDepth = 64;

// Read access to the definitions an evaluation needs. Implemented by storage snapshots.
class EvaluationData {
public:
    virtual ~EvaluationData() = default;
    virtual const Flag* flag(std::string_view name) const = 0;
    virtual const RuleBasedSegment* rule_based_segment(std::string_view name) const = 0;
    virtual bool SegmentContains(std::string_view segment, std::string_view key) const = 0;
    // Backends without large-segment data must fail evaluation, not return false: a
    // negated matcher would otherwise grant a treatment using unknown membership.
    virtual bool LargeSegmentContains(std::string_view, std::string_view) const {
        throw std::runtime_error("large-segment membership is unavailable");
    }
    // Whether this backend has large-segment data at all (client-side). A large segment excluded from a
    // rule-based segment excludes nobody where it has none.
    virtual bool HasLargeSegments() const { return false; }
};

// Why an evaluation returned control (or its fallback) instead of a computed treatment.
enum class EvaluationError { kNotReady, kFlagNotFound, kInvalidInput, kException };

struct EvaluationResult {
    std::string treatment;
    std::optional<std::string> config;
    std::optional<std::string> label;
    std::optional<std::int64_t> change_number;
    bool impressions_disabled = false;
    std::optional<EvaluationError> error;
    // Why the evaluation threw, when `error` is kException: a fixed description or a bounded exception message.
    std::optional<std::string> exception;
};

// Python Splitter.get_treatment.
const std::string& TreatmentForPartitions(std::string_view key, std::int64_t seed,
                                          const std::vector<Partition>& partitions, HashAlgorithm algo);

// Decides the treatment of one flag for one key. `Client` depends on this interface, not on how the
// answer is produced, so the way a treatment is computed can change without touching validation,
// impressions or fallbacks.
//
// `LocalEvaluator` is the only implementation: it runs the rules engine in this process
// ("local evaluation" in Harness's documentation). A thin SDK's remote evaluation would be a second
// implementation that looks the answer up instead (see ARCHITECTURE.md, "Remote evaluation").
class Evaluator {
public:
    virtual ~Evaluator() = default;

    const FallbackTreatmentsConfig& fallback() const noexcept { return fallback_; }

    // control result for a flag that was not evaluated, with fallback treatments applied.
    EvaluationResult ControlResult(std::string_view flag, std::optional<std::string> label,
                                   EvaluationError error) const;

    // Evaluates `flag` for a key. Never throws: internal problems yield control (or the
    // fallback treatment) with label "exception". `attributes` is an object or null. `data` is the
    // definitions the evaluation reads; an implementation that does not read definitions ignores it.
    virtual EvaluationResult Evaluate(const EvaluationData& data, std::string_view key,
                                      std::optional<std::string_view> bucketing_key, std::string_view flag,
                                      const Json* attributes) const noexcept = 0;

protected:
    Evaluator() = default;
    explicit Evaluator(FallbackTreatmentsConfig fallback) : fallback_(std::move(fallback)) {}

private:
    FallbackTreatmentsConfig fallback_;
};

// Local evaluation: matches the flag's conditions, segments and rollout in this process, over the
// stored definitions in `data`. Same input, same output; it does no I/O.
class LocalEvaluator final : public Evaluator {
public:
    LocalEvaluator() = default;
    explicit LocalEvaluator(FallbackTreatmentsConfig fallback) : Evaluator(std::move(fallback)) {}

    EvaluationResult Evaluate(const EvaluationData& data, std::string_view key,
                              std::optional<std::string_view> bucketing_key, std::string_view flag,
                              const Json* attributes) const noexcept override;

private:
    struct Ctx;

    EvaluationResult Eval(const EvaluationData& data, std::string_view key, std::optional<std::string_view> bucketing,
                          std::string_view name, const Json* attrs, std::uint32_t depth,
                          bool apply_fallback = true) const;
    std::pair<const std::string*, std::optional<std::string>> TreatmentForFlag(
        const EvaluationData& data, const Flag& flag, std::string_view key, std::optional<std::string_view> bucketing,
        const Json* attrs, std::uint32_t depth) const;
    bool ConditionMatches(const Ctx& ctx, const Condition& condition) const;
    bool MatcherMatches(const Ctx& ctx, const Matcher& m) const;
    bool in_rule_based_segment(const Ctx& ctx, const std::string& name, std::uint32_t depth) const;
    bool AnyConditionMatches(const Ctx& ctx, const std::vector<Condition>& conditions, std::uint32_t depth) const;
    bool ExcludedBySegments(const Ctx& ctx, const std::vector<ExcludedSegment>& excluded, std::uint32_t depth) const;
};

}  // namespace split::core

#endif
