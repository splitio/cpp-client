#ifndef SPLIT_RUNTIME_SNAPSHOT_CACHE_HPP_
#define SPLIT_RUNTIME_SNAPSHOT_CACHE_HPP_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/json.hpp"
#include "runtime/api.hpp"
#include "runtime/storage.hpp"

namespace split::runtime {

// A place to keep the last synchronized rollout plan between runs, so a restart can evaluate from slightly
// stale data while the first sync runs. The runtime only knows this interface; the client-side library
// supplies the one implementation (the on-disk device cache), through `Flavor::MakeCache`.
class SnapshotCache {
public:
    struct Loaded {
        std::vector<core::Json> flags;
        std::vector<core::Json> rule_based_segments;
        std::int64_t flags_till = -1;
        std::int64_t rule_based_segments_till = -1;
        MembershipState memberships;
        std::int64_t saved_ms = 0;
    };

    virtual ~SnapshotCache() = default;

    // The stored data, or nullopt when there is none or it cannot be used. Never throws.
    virtual std::optional<Loaded> Load(std::int64_t now_ms) = 0;

    // Mirrors one applied `splitChanges` page. `clear` replaces everything recorded so far.
    virtual void RecordFlags(const SplitChanges& changes, bool clear) = 0;
    // Mirrors a feature flag kill applied to the stored flag (SPLIT_KILL).
    virtual void RecordKill(const std::string& name, const std::string& default_treatment,
                            std::int64_t change_number) = 0;
    virtual void RecordMemberships(const MembershipState& memberships) = 0;

    // Writes what changed when it is time to; `force` writes now. Failures are logged and never thrown.
    virtual void SaveIfDue(bool force, std::int64_t now_ms) = 0;
};

}  // namespace split::runtime

#endif
