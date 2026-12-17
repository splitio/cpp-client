#include "client_side/key_registry.hpp"

#include <algorithm>
#include <utility>

namespace split::runtime {

KeyRegistry::KeyRegistry(std::string bootstrap_key) : bootstrap_key_(std::move(bootstrap_key)) {}

bool KeyRegistry::Add(const std::string& key) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (key == bootstrap_key_) {
        if (bootstrap_served_) return false;
        bootstrap_served_ = true;
        ++version_;
        return true;
    }
    if (std::find(others_.begin(), others_.end(), key) != others_.end()) return false;
    if (others_.size() + (bootstrap_served_ ? 1 : 0) >= kMaxKeys) return false;
    others_.push_back(key);
    ++version_;
    return true;
}

bool KeyRegistry::Remove(const std::string& key) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = std::find(others_.begin(), others_.end(), key);
    if (it == others_.end()) return false;
    others_.erase(it);
    ++version_;
    return true;
}

bool KeyRegistry::Retire(const std::string& key) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (key == bootstrap_key_) {
        if (!bootstrap_served_) return false;
        bootstrap_served_ = false;
    } else {
        const auto it = std::find(others_.begin(), others_.end(), key);
        if (it == others_.end()) return false;
        others_.erase(it);
    }
    ++version_;
    return true;
}

bool KeyRegistry::Contains(const std::string& key) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return (key == bootstrap_key_ && bootstrap_served_) ||
           std::find(others_.begin(), others_.end(), key) != others_.end();
}

std::vector<std::string> KeyRegistry::Keys() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> keys;
    keys.reserve(others_.size() + 1);
    if (bootstrap_served_) keys.push_back(bootstrap_key_);
    keys.insert(keys.end(), others_.begin(), others_.end());
    return keys;
}

std::uint64_t KeyRegistry::version() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return version_;
}

}  // namespace split::runtime
