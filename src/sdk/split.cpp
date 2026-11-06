#include "split/split.hpp"

#include "sdk/inner.hpp"
#include "sdk/try_create.hpp"

namespace split {

namespace {

using core::Method;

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

std::string SplitClient::GetTreatment(const Key& key, const std::string& flag, const Attributes* attributes,
                                      const EvaluationOptions* options) const {
    return inner_->Treatment(Method::kTreatment, key, flag, attributes, options).treatment;
}

TreatmentWithConfig SplitClient::GetTreatmentWithConfig(const Key& key, const std::string& flag,
                                                        const Attributes* attributes,
                                                        const EvaluationOptions* options) const {
    return Single(inner_->Treatment(Method::kTreatmentWithConfig, key, flag, attributes, options));
}

TreatmentDetails SplitClient::GetTreatmentDetails(const Key& key, const std::string& flag, const Attributes* attributes,
                                                  const EvaluationOptions* options) const {
    auto r = inner_->Treatment(Method::kTreatmentWithConfig, key, flag, attributes, options);
    return TreatmentDetails{std::move(r.treatment), std::move(r.config), std::move(r.label), r.change_number,
                            ToPublic(r.error)};
}

Treatments SplitClient::GetTreatments(const Key& key, const std::vector<std::string>& flags,
                                      const Attributes* attributes, const EvaluationOptions* options) const {
    return TreatmentMap(inner_->treatments(Method::kTreatments, key, flags, false, attributes, options));
}

TreatmentsWithConfig SplitClient::GetTreatmentsWithConfig(const Key& key, const std::vector<std::string>& flags,
                                                          const Attributes* attributes,
                                                          const EvaluationOptions* options) const {
    return ConfigMap(inner_->treatments(Method::kTreatmentsWithConfig, key, flags, false, attributes, options));
}

Treatments SplitClient::GetTreatmentsByFlagSet(const Key& key, const std::string& flag_set,
                                               const Attributes* attributes, const EvaluationOptions* options) const {
    return TreatmentMap(inner_->treatments(Method::kTreatmentsByFlagSet, key, {flag_set}, true, attributes, options));
}

Treatments SplitClient::GetTreatmentsByFlagSets(const Key& key, const std::vector<std::string>& flag_sets,
                                                const Attributes* attributes, const EvaluationOptions* options) const {
    return TreatmentMap(inner_->treatments(Method::kTreatmentsByFlagSets, key, flag_sets, true, attributes, options));
}

TreatmentsWithConfig SplitClient::GetTreatmentsWithConfigByFlagSet(const Key& key, const std::string& flag_set,
                                                                   const Attributes* attributes,
                                                                   const EvaluationOptions* options) const {
    return ConfigMap(
        inner_->treatments(Method::kTreatmentsWithConfigByFlagSet, key, {flag_set}, true, attributes, options));
}

TreatmentsWithConfig SplitClient::GetTreatmentsWithConfigByFlagSets(const Key& key,
                                                                    const std::vector<std::string>& flag_sets,
                                                                    const Attributes* attributes,
                                                                    const EvaluationOptions* options) const {
    return ConfigMap(
        inner_->treatments(Method::kTreatmentsWithConfigByFlagSets, key, flag_sets, true, attributes, options));
}

bool SplitClient::Track(const std::string& key, const std::string& traffic_type, const std::string& event_type,
                        std::optional<double> value, const Properties* properties) const {
    return inner_->Track(key, traffic_type, event_type, value, properties);
}

bool SplitClient::Flush(std::chrono::milliseconds timeout) const { return inner_->Flush(timeout); }

void SplitClient::On(SdkEvent event, EventHandler handler) const { inner_->On(event, std::move(handler)); }

void SplitClient::Destroy() const { inner_->Destroy(); }

std::vector<std::string> SplitManager::SplitNames() const { return inner_->SplitNames(); }

std::vector<SplitView> SplitManager::Splits() const { return inner_->Splits(); }

std::optional<SplitView> SplitManager::Split(const std::string& name) const { return inner_->Split(name); }

void SplitManager::BlockUntilReady(std::chrono::milliseconds timeout) const { inner_->BlockUntilReady(timeout); }

ServerSideFactory::ServerSideFactory(const std::string& sdk_key, const Config& config)
    : Factory(detail::Inner::Create(sdk_key, config, std::nullopt)) {}

ClientSideFactory::ClientSideFactory(const std::string& sdk_key, const std::string& device_key, const Config& config)
    : Factory(detail::Inner::Create(sdk_key, config, device_key)) {}

CreateResult<ServerSideFactory> ServerSideFactory::TryCreate(const std::string& sdk_key, const Config& config) {
    return detail::TryCreate<ServerSideFactory>([&] { return ServerSideFactory(sdk_key, config); });
}

CreateResult<ClientSideFactory> ClientSideFactory::TryCreate(const std::string& sdk_key, const std::string& device_key,
                                                             const Config& config) {
    return detail::TryCreate<ClientSideFactory>([&] { return ClientSideFactory(sdk_key, device_key, config); });
}

SplitClient Factory::client() const { return SplitClient(inner_); }

SplitManager Factory::Manager() const { return SplitManager(inner_); }

std::optional<std::string> Factory::DeviceKey() const { return inner_->device_key(); }

void Factory::SetUserConsent(UserConsent consent) const { inner_->SetUserConsent(consent); }

UserConsent Factory::user_consent() const { return inner_->user_consent(); }

void Factory::BlockUntilReady(std::chrono::milliseconds timeout) const { inner_->BlockUntilReady(timeout); }

bool Factory::IsReady() const { return inner_->IsReady(); }

bool Factory::IsDestroyed() const { return inner_->IsDestroyed(); }

Status Factory::status() const { return inner_->status(); }

void Factory::Destroy() const { inner_->Destroy(); }

}  // namespace split
