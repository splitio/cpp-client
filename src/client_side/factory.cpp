#include "split/client_side.hpp"

#include "client_side/product_config.hpp"
#include "sdk/evaluation_args.hpp"
#include "sdk/inner.hpp"
#include "sdk/try_create.hpp"

namespace split::client_side {

namespace {

using core::Method;
using detail::Optional;

TreatmentWithConfig Single(core::EvaluationResult r) {
    return TreatmentWithConfig{std::move(r.treatment), std::move(r.config)};
}

std::optional<EvaluationError> ToPublic(const std::optional<core::EvaluationError>& e) {
    if (!e) return std::nullopt;
    switch (*e) {
        case core::EvaluationError::kNotReady: return EvaluationError::kNotReady;
        case core::EvaluationError::kFlagNotFound: return EvaluationError::kFlagNotFound;
        case core::EvaluationError::kInvalidInput: return EvaluationError::kInvalidInput;
        case core::EvaluationError::kException: return EvaluationError::kException;
    }
    return EvaluationError::kException;
}

Treatments TreatmentMap(core::Treatments results) {
    Treatments out;
    for (auto& [name, t] : results) out.emplace(std::move(name), std::move(t.treatment));
    return out;
}

TreatmentsWithConfig ConfigMap(core::Treatments results) {
    TreatmentsWithConfig out;
    for (auto& [name, t] : results) {
        out.emplace(std::move(name), TreatmentWithConfig{std::move(t.treatment), std::move(t.config)});
    }
    return out;
}

}  // namespace

std::string SplitClient::GetTreatment(const std::string& flag, const Attributes& attributes,
                                      const EvaluationOptions& options) const {
    return inner_->Treatment(Method::kTreatment, key_, flag, Optional(attributes), Optional(options)).treatment;
}

TreatmentWithConfig SplitClient::GetTreatmentWithConfig(const std::string& flag, const Attributes& attributes,
                                                        const EvaluationOptions& options) const {
    return Single(inner_->Treatment(Method::kTreatmentWithConfig, key_, flag, Optional(attributes), Optional(options)));
}

TreatmentDetails SplitClient::GetTreatmentDetails(const std::string& flag, const Attributes* attributes,
                                                  const EvaluationOptions* options) const {
    auto r = inner_->Treatment(Method::kTreatmentWithConfig, key_, flag, attributes, options);
    return TreatmentDetails{std::move(r.treatment), std::move(r.config), std::move(r.label), r.change_number,
                            ToPublic(r.error)};
}

Treatments SplitClient::GetTreatments(const std::vector<std::string>& flags, const Attributes& attributes,
                                      const EvaluationOptions& options) const {
    return TreatmentMap(
        inner_->treatments(Method::kTreatments, key_, flags, false, Optional(attributes), Optional(options)));
}

TreatmentsWithConfig SplitClient::GetTreatmentsWithConfig(const std::vector<std::string>& flags,
                                                          const Attributes& attributes,
                                                          const EvaluationOptions& options) const {
    return ConfigMap(
        inner_->treatments(Method::kTreatmentsWithConfig, key_, flags, false, Optional(attributes), Optional(options)));
}

Treatments SplitClient::GetTreatmentsByFlagSet(const std::string& flag_set, const Attributes& attributes,
                                               const EvaluationOptions& options) const {
    return TreatmentMap(inner_->treatments(Method::kTreatmentsByFlagSet, key_, {flag_set}, true, Optional(attributes),
                                           Optional(options)));
}

Treatments SplitClient::GetTreatmentsByFlagSets(const std::vector<std::string>& flag_sets, const Attributes& attributes,
                                                const EvaluationOptions& options) const {
    return TreatmentMap(inner_->treatments(Method::kTreatmentsByFlagSets, key_, flag_sets, true, Optional(attributes),
                                           Optional(options)));
}

TreatmentsWithConfig SplitClient::GetTreatmentsWithConfigByFlagSet(const std::string& flag_set,
                                                                   const Attributes& attributes,
                                                                   const EvaluationOptions& options) const {
    return ConfigMap(inner_->treatments(Method::kTreatmentsWithConfigByFlagSet, key_, {flag_set}, true,
                                        Optional(attributes), Optional(options)));
}

TreatmentsWithConfig SplitClient::GetTreatmentsWithConfigByFlagSets(const std::vector<std::string>& flag_sets,
                                                                    const Attributes& attributes,
                                                                    const EvaluationOptions& options) const {
    return ConfigMap(inner_->treatments(Method::kTreatmentsWithConfigByFlagSets, key_, flag_sets, true,
                                        Optional(attributes), Optional(options)));
}

bool SplitClient::Track(const std::string& traffic_type, const std::string& event_type, std::optional<double> value,
                        const Properties& properties) const {
    return inner_->Track(key_.matching_key, traffic_type, event_type, value, Optional(properties));
}

bool SplitClient::Flush(std::chrono::milliseconds timeout) const { return inner_->Flush(timeout); }

void SplitClient::On(SdkEvent event, EventHandler handler) const {
    inner_->On(key_.matching_key, event, std::move(handler));
}

void SplitClient::BlockUntilReady(std::chrono::milliseconds timeout) const {
    inner_->BlockUntilReady(key_.matching_key, timeout);
}

bool SplitClient::IsReady() const { return inner_->KeyReady(key_.matching_key); }

void SplitClient::Destroy() const {
    if (inner_->DestroyKey(key_.matching_key)) return;
    if (inner_->device_key() && *inner_->device_key() == key_.matching_key) {
        inner_->logger().Info("client: the first key lives as long as the factory; call Destroy() on the factory");
    }
}

SplitFactory::SplitFactory(const std::string& sdk_key, const Key& key, const Config& config)
    : Factory(detail::Inner::Create(detail::ClientSideEdition(), sdk_key, config, detail::ClientProductConfig(config),
                                    key.matching_key, key.bucketing_key)),
      first_key_(key) {}

CreateResult<SplitFactory> SplitFactory::TryCreate(const std::string& sdk_key, const Key& key, const Config& config) {
    return detail::TryCreate<SplitFactory>([&] { return SplitFactory(sdk_key, key, config); });
}

SplitFactory SplitFactory::Create(const std::string& sdk_key, const Key& key, const Config& config) {
    auto created = TryCreate(sdk_key, key, config);
    if (created.value) return std::move(*created.value);
    const runtime::Logger logger = detail::MakeLogger(config.logger);
    logger.Error(std::string("factory instantiation failed, the factory does nothing: ") +
                 (created.error ? created.error->what() : "unknown error"));
    return SplitFactory(detail::Inner::CreateNoOp(config), key);
}

SplitClient SplitFactory::client() const { return SplitClient(inner(), first_key_); }

SplitClient SplitFactory::client(const Key& key) const {
    if (inner()->AddKey(key.matching_key, key.bucketing_key)) return SplitClient(inner(), key);
    return SplitClient(inner()->SharedNoOp(), key);
}

}  // namespace split::client_side
