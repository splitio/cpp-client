#ifndef SPLIT_OPENFEATURE_HPP_
#define SPLIT_OPENFEATURE_HPP_

// OpenFeature provider for the Harness FME (Split) SDK. Link split::openfeature (build with
// -DSPLIT_OPENFEATURE=ON).
//
//     auto factory = split::server_side::SplitFactory::Create("YOUR_SDK_KEY");
//     auto& api = openfeature::OpenFeatureAPI::GetInstance();
//     api.SetProviderAndWait(std::make_shared<split::SplitProvider>(factory));
//     auto ctx = openfeature::EvaluationContext::Builder().WithTargetingKey("user-1").build();
//     bool on = api.GetClient()->GetBooleanValue("new_checkout", false, ctx);
//
// Follows the Split providers for Go and Java:
// - The targeting key is the Split key; every other attribute is passed to the evaluation.
//   A missing or empty targeting key returns the default with TARGETING_KEY_MISSING.
// - With a client_side::SplitFactory the provider is bound to the factory's single target:
//   a missing or empty targeting key evaluates that target, and any other targeting key
//   returns the default with INVALID_CONTEXT without evaluating or recording an impression.
//   Changing the target means a new factory and provider.
// - control returns the default: FLAG_NOT_FOUND (reason DEFAULT) for a missing flag,
//   PROVIDER_NOT_READY before the SDK is ready, PROVIDER_FATAL once the factory is destroyed,
//   and GENERAL for an invalid key or flag name, an evaluation exception, or an existing flag
//   whose rules produced control, e.g. an unsupported matcher (reason ERROR).
// - A configured fallback treatment is used like a treatment, with reason DEFAULT, whether the
//   flag is missing or exists and produced control.
// - Reason DISABLED for a killed flag, DEFAULT for the default rule, TARGETING_MATCH otherwise.
// - Booleans accept "on"/"true" and "off"/"false"; integers and doubles are parsed from the
//   treatment like Go's strconv.ParseInt(s, 10, 64) and ParseFloat(s, 64), independent of the
//   process locale (overflow is an error, "nan(...)" is rejected); objects are the treatment
//   parsed as a JSON object. Anything else returns the default with PARSE_ERROR.
// - The variant is the treatment; a treatment configuration is in the flag metadata as "config".
// - An Init timeout leaves the provider in the ERROR status; evaluations return
//   PROVIDER_NOT_READY until the SDK is ready, then resolve normally (v0.1.4 has no events, so
//   the status is not updated).

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include "openfeature/provider.h"
#include "split/factory.hpp"

namespace split {

class SplitProvider : public openfeature::FeatureProvider {
public:
    // Init waits up to `ready_timeout` for the SDK; a timeout fails initialization.
    // `factory` is a server_side::SplitFactory or a client_side::SplitFactory; include the product's header
    // before constructing. Both are served by this one implementation, which only needs the target the
    // product header describes (MakeEvaluationTarget, found through the factory's namespace).
    template <typename ProductFactory, typename = decltype(MakeEvaluationTarget(std::declval<const ProductFactory&>()))>
    explicit SplitProvider(const ProductFactory& factory,
                           std::chrono::milliseconds ready_timeout = std::chrono::seconds(10))
        : SplitProvider(MakeEvaluationTarget(factory), ready_timeout) {}

    // The same from an already built target.
    explicit SplitProvider(EvaluationTarget target, std::chrono::milliseconds ready_timeout = std::chrono::seconds(10));

    openfeature::Metadata GetMetadata() const override;
    absl::Status Init(const openfeature::EvaluationContext& ctx) override;
    // Does not destroy the factory, which the application owns.
    absl::Status Shutdown() override;

    absl::StatusOr<std::unique_ptr<openfeature::BoolResolutionDetails>> GetBooleanEvaluation(
        std::string_view flag, bool default_value, const openfeature::EvaluationContext& ctx) override;
    absl::StatusOr<std::unique_ptr<openfeature::StringResolutionDetails>> GetStringEvaluation(
        std::string_view flag, std::string_view default_value, const openfeature::EvaluationContext& ctx) override;
    absl::StatusOr<std::unique_ptr<openfeature::IntResolutionDetails>> GetIntegerEvaluation(
        std::string_view flag, int64_t default_value, const openfeature::EvaluationContext& ctx) override;
    absl::StatusOr<std::unique_ptr<openfeature::DoubleResolutionDetails>> GetDoubleEvaluation(
        std::string_view flag, double default_value, const openfeature::EvaluationContext& ctx) override;
    absl::StatusOr<std::unique_ptr<openfeature::ObjectResolutionDetails>> GetObjectEvaluation(
        std::string_view flag, openfeature::Value default_value, const openfeature::EvaluationContext& ctx) override;

    // OpenFeature evaluation context attributes as Split attributes. Strings, booleans,
    // integers, floating-point numbers, lists of strings and time points (as epoch ms) are
    // passed, held directly or as openfeature::Value; unsigned integers above INT64_MAX and
    // other values are skipped.
    static Attributes attributes(const openfeature::EvaluationContext& ctx);

private:
    template <typename T, typename Parse>
    std::unique_ptr<openfeature::ResolutionDetails<T>> Evaluate(std::string_view flag, T default_value,
                                                                const openfeature::EvaluationContext& ctx, Parse parse);

    EvaluationTarget target_;
    std::chrono::milliseconds ready_timeout_;
};

}  // namespace split

#endif
