#ifndef SPLIT_SDK_EVALUATION_MODE_HPP_
#define SPLIT_SDK_EVALUATION_MODE_HPP_

#include <memory>
#include <utility>

#include "core/evaluator.hpp"
#include "core/fallback.hpp"

namespace split::detail {

// Where a flag is evaluated. This is the first of the three questions in ARCHITECTURE.md ("Modes"),
// and the one Harness's "Remote vs local evaluation" page is about.
//
// Only local evaluation exists. The SDK downloads (or reads) the rollout plan and decides treatments
// in this process, so the user's attributes never leave the device. Remote evaluation, used by the
// thin SDKs, sends the target to a Remote Evaluator and caches its answers; it is not built (see
// ARCHITECTURE.md, "Remote evaluation"). A value for it is added when it is, not before: an
// enumerator nothing implements would be dead code to test and maintain, and a public option for it
// would be API to keep.
enum class EvaluationMode {
    // Evaluate in this process with `core::LocalEvaluator`. The default and the only mode.
    kLocal,
};

// The evaluator for `mode`, with `fallback` applied to results that are not evaluated. This is the one
// place that maps a mode to an implementation; add a case here and nowhere else.
inline std::shared_ptr<const core::Evaluator> MakeEvaluator(EvaluationMode mode,
                                                            core::FallbackTreatmentsConfig fallback) {
    switch (mode) {
        case EvaluationMode::kLocal: break;
    }
    return std::make_shared<const core::LocalEvaluator>(std::move(fallback));
}

}  // namespace split::detail

#endif
