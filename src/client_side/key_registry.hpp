#ifndef SPLIT_CLIENT_SIDE_KEY_REGISTRY_HPP_
#define SPLIT_CLIENT_SIDE_KEY_REGISTRY_HPP_

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "runtime/flavor.hpp"

namespace split::runtime {

// The matching keys a client-side SDK serves. The first one, the bootstrap key, is given when the
// factory is created and lives as long as it does. Others are added and removed as the application
// asks for clients of other keys. Safe to call from any thread.
class KeyRegistry {
public:
    static constexpr std::size_t kMaxKeys = kMaxClientKeys;

    explicit KeyRegistry(std::string bootstrap_key);

    const std::string& bootstrap_key() const noexcept { return bootstrap_key_; }

    // True when `key` was not served and is now. False when it already was or the limit is reached.
    bool Add(const std::string& key);
    // True when `key` was served and no longer is. The bootstrap key cannot be removed.
    bool Remove(const std::string& key);
    // Retires any served key, including bootstrap when its last client is destroyed. A later Add may re-register it.
    bool Retire(const std::string& key);

    bool Contains(const std::string& key) const;
    // Every served key, the bootstrap key first, the others in the order they were added.
    std::vector<std::string> Keys() const;
    // Changes whenever a key is added or removed, so a streaming connection can tell its token no
    // longer covers the keys.
    std::uint64_t version() const;

private:
    const std::string bootstrap_key_;
    mutable std::mutex mutex_;
    std::vector<std::string> others_;
    bool bootstrap_served_ = true;
    std::uint64_t version_ = 0;
};

}  // namespace split::runtime

#endif
