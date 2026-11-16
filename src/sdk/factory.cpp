#include "split/factory.hpp"

#include "sdk/inner.hpp"

namespace split {

std::vector<std::string> SplitManager::SplitNames() const { return inner_->SplitNames(); }

std::vector<SplitView> SplitManager::Splits() const { return inner_->Splits(); }

std::optional<SplitView> SplitManager::Split(const std::string& name) const { return inner_->Split(name); }

void SplitManager::BlockUntilReady(std::chrono::milliseconds timeout) const { inner_->BlockUntilReady(timeout); }

SplitManager Factory::manager() const { return SplitManager(inner_); }

void Factory::SetUserConsent(UserConsent consent) const { inner_->SetUserConsent(consent); }

UserConsent Factory::user_consent() const { return inner_->user_consent(); }

void Factory::BlockUntilReady(std::chrono::milliseconds timeout) const { inner_->BlockUntilReady(timeout); }

bool Factory::WaitUntilReady(std::chrono::milliseconds timeout) const {
    return inner_->WaitReady(inner_->device_key().value_or(""), timeout);
}

bool Factory::IsReady() const { return inner_->IsReady(); }

bool Factory::IsDestroyed() const { return inner_->IsDestroyed(); }

Status Factory::status() const { return inner_->status(); }

void Factory::Destroy() const { inner_->Destroy(); }

}  // namespace split
