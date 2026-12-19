#include "split/factory.hpp"

#include "sdk/inner.hpp"

namespace split {

std::vector<std::string> SplitManager::Names() const { return inner_->Names(); }

std::vector<SplitView> SplitManager::Splits() const { return inner_->Splits(); }

std::optional<SplitView> SplitManager::Split(const std::string& name) const { return inner_->Split(name); }

SplitManager Factory::manager() const { return SplitManager(inner_); }

void Factory::SetUserConsent(UserConsent consent) const { inner_->SetUserConsent(consent); }

UserConsent Factory::user_consent() const { return inner_->user_consent(); }

bool Factory::IsReady() const { return inner_->IsReady(); }

bool Factory::IsDestroyed() const { return inner_->IsDestroyed(); }

Status Factory::status() const { return inner_->status(); }

void Factory::SetLogLevel(LogLevel level) const { inner_->SetLogLevel(level); }

LogLevel Factory::log_level() const { return inner_->log_level(); }

void Factory::Destroy() const { inner_->Destroy(); }

}  // namespace split
