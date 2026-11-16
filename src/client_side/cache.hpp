#ifndef SPLIT_CLIENT_SIDE_CACHE_HPP_
#define SPLIT_CLIENT_SIDE_CACHE_HPP_

#include <chrono>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "core/json.hpp"
#include "runtime/api.hpp"
#include "runtime/config.hpp"
#include "runtime/logger.hpp"
#include "runtime/storage.hpp"

namespace split::runtime {

// Client-side persistent cache. Like the Harness mobile and browser SDKs it keeps the last
// synchronized rollout plan on the device, so a restart can evaluate immediately (and offline)
// from slightly stale data while the network sync runs. It is a single JSON file, written
// atomically (temporary file, then rename) with owner-only permissions.
//
// The file holds the flag and rule-based segment definitions as the service sent them, plus
// the device key's segment memberships. It never holds the SDK key, the device key or any
// impression or event: those enter the file name and the validity check only as a 64-bit
// hash, so a file written for another key, SDK key or flag sets filter is not used. Anyone
// who can read the file can read the targeting rules, so the directory must be private to
// the application. `CacheConfig` is in runtime/config.hpp.

class DeviceCache {
public:
    struct Loaded {
        std::vector<core::Json> flags;
        std::vector<core::Json> rule_based_segments;
        std::int64_t flags_till = -1;
        std::int64_t rule_based_segments_till = -1;
        MembershipState memberships;
        std::int64_t saved_ms = 0;
    };

    // `identity` is hashed into the file name; pass the SDK key, device key and flag sets filter.
    DeviceCache(CacheConfig config, const std::vector<std::string>& identity, Logger logger);

    // The stored data, or nullopt when there is none, it expired, it was written for another
    // identity, `clear_on_init` discarded it, or it is unreadable. Never throws.
    std::optional<Loaded> Load(std::int64_t now_ms);

    // Mirrors one applied `splitChanges` page. `clear` replaces everything recorded so far.
    void RecordFlags(const SplitChanges& changes, bool clear);
    void RecordMemberships(const MembershipState& memberships);

    // Writes the file when something changed and flags and memberships are both present.
    // Unless `force`, it writes at most once per `kMinSaveInterval`, except the first time.
    // Failures are logged once per kind and never thrown.
    void SaveIfDue(bool force, std::int64_t now_ms);

    const std::string& path() const noexcept { return path_; }

    static constexpr std::chrono::milliseconds kMinSaveInterval{5000};
    static constexpr std::int64_t kFormatVersion = 1;
    // The file is not read beyond this size.
    static constexpr std::uintmax_t kMaxFileBytes = 64ull * 1024 * 1024;

private:
    bool WriteLocked(std::int64_t now_ms);

    CacheConfig config_;
    std::string fingerprint_;
    std::string path_;
    Logger logger_;

    std::mutex mutex_;
    std::map<std::string, core::Json> flags_;
    std::map<std::string, core::Json> rule_based_segments_;
    std::int64_t flags_till_ = -1;
    std::int64_t rule_based_segments_till_ = -1;
    std::optional<MembershipState> memberships_;
    bool dirty_ = false;
    bool saved_once_ = false;
    std::int64_t last_save_ms_ = 0;
    std::int64_t cleared_ms_ = 0;
    bool write_error_logged_ = false;
};

}  // namespace split::runtime

#endif
