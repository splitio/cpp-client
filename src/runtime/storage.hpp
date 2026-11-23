#ifndef SPLIT_RUNTIME_STORAGE_HPP_
#define SPLIT_RUNTIME_STORAGE_HPP_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/client.hpp"
#include "core/model.hpp"

namespace split::runtime {

// In-memory storage, ported from `storage.rs` (Python `storage/inmemmory.py`). Readers take an
// immutable Snapshot; writers build a new one and swap it in, so evaluation never waits on
// synchronization.

using NameSet = std::set<std::string>;

// Standard segments referenced by matchers, and for a rule-based segment also by exclusions.
NameSet SegmentNames(const core::Flag& flag);
NameSet SegmentNames(const core::RuleBasedSegment& segment);

// Configured flag sets filter (`storage/__init__.py` `FlagSetsFilter`).
class FlagSetsFilter {
public:
    FlagSetsFilter() = default;
    explicit FlagSetsFilter(const std::vector<std::string>& sets);

    bool ShouldFilter() const noexcept { return !sets_.empty(); }
    bool SetExists(const std::string& set) const;
    bool Intersects(const core::StringSet& sets) const;
    // Comma-joined sorted sets for the `sets` query parameter, or nullopt without a filter.
    std::optional<std::string> QueryValue() const;

private:
    NameSet sets_;
};

struct Segment {
    core::StringSet keys;
    std::int64_t change_number = -1;
};

// Segment memberships of one matching key, replaced as a whole on every successful fetch.
struct MembershipState {
    NameSet segments;
    NameSet large_segments;
    std::optional<std::int64_t> segments_change_number;
    std::optional<std::int64_t> large_segments_change_number;
};

// Immutable view of all stored definitions.
class Snapshot : public core::ClientData {
public:
    // Client-side mode: segment answers come from the memberships stored for the key asked about,
    // and only for keys that have some stored.
    bool client_side() const noexcept { return client_side_; }
    // True once memberships were stored for `key`.
    bool MembershipsLoaded(const std::string& key) const { return memberships_.count(key) > 0; }
    // Empty until memberships are loaded for `key`.
    const MembershipState& memberships(const std::string& key) const;

    std::int64_t flag_change_number() const noexcept { return flag_change_number_; }
    std::int64_t RuleBasedSegmentChangeNumber() const noexcept { return rbs_change_number_; }
    // nullopt when the segment was never fetched.
    std::optional<std::int64_t> SegmentChangeNumber(const std::string& name) const;

    std::vector<std::string> FlagNames() const;  // sorted
    std::size_t FlagCount() const noexcept { return flags_.size(); }
    std::size_t SegmentCount() const noexcept { return segments_.size(); }
    // Keys across all stored segments (`get_segments_keys_count`).
    std::size_t SegmentKeyCount() const;
    // Standard segments referenced by stored flags and rule-based segments.
    NameSet ReferencedSegmentNames() const;

    const core::Flag* flag(std::string_view name) const override;
    const core::RuleBasedSegment* rule_based_segment(std::string_view name) const override;
    // Client-side mode answers from the memberships of `key` and throws for a key that has none stored.
    bool SegmentContains(std::string_view segment, std::string_view key) const override;
    // Client-side mode only; throws in server mode, where large segments are not synchronized.
    bool LargeSegmentContains(std::string_view segment, std::string_view key) const override;
    bool HasLargeSegments() const override { return client_side_; }
    std::vector<std::string> FlagNamesBySets(const std::vector<std::string>& flag_sets) const override;
    bool TrafficTypeExists(std::string_view traffic_type) const override;

private:
    friend class InMemoryStorage;
    void PutFlag(std::shared_ptr<const core::Flag> flag);
    bool RemoveFlag(const std::string& name);

    std::unordered_map<std::string, std::shared_ptr<const core::Flag>> flags_;
    std::int64_t flag_change_number_ = -1;
    std::unordered_map<std::string, std::shared_ptr<const core::RuleBasedSegment>> rule_based_segments_;
    std::int64_t rbs_change_number_ = -1;
    std::unordered_map<std::string, std::shared_ptr<const Segment>> segments_;
    // Change number of each local kill not yet superseded by a fetched definition.
    std::unordered_map<std::string, std::int64_t> local_kills_;
    std::unordered_map<std::string, std::size_t> traffic_types_;
    std::unordered_map<std::string, NameSet> flag_sets_;
    bool client_side_ = false;
    // Client-side mode: the memberships of every key the SDK serves.
    std::unordered_map<std::string, std::shared_ptr<const MembershipState>> memberships_;
};

// Thread-safe storage: reads take a short lock to copy a pointer; updates are serialized and
// copy-on-write. Change numbers never go back: an update whose `till` is lower than the stored
// one is ignored, so a slow response finishing after a newer one cannot restore older data.
// `clear` (API spec version switch) and `till == -1` (localhost reload) are always applied.
class InMemoryStorage {
public:
    // `client_side` stores segment memberships per matching key instead of segment definitions.
    explicit InMemoryStorage(FlagSetsFilter filter = {}, bool client_side = false);

    const FlagSetsFilter& flag_sets_filter() const noexcept { return filter_; }

    // Current snapshot. Never waits for an update in progress.
    std::shared_ptr<const Snapshot> snapshot() const;

    // Applies a `splitChanges` page (`update_feature_flag_storage`): active flags that pass the
    // filter are stored, all others removed. A flag older than its local kill is skipped.
    // Returns the standard segments the stored flags reference and the names that changed; both
    // empty for a stale page.
    std::pair<NameSet, NameSet> UpdateFlags(std::vector<core::Flag> flags, std::int64_t till, bool clear);

    // Replaces every flag without the flag sets filter (localhost legacy and YAML files,
    // `_synchronize_legacy`). Returns the added and removed names.
    NameSet ReplaceFlags(std::vector<core::Flag> flags, std::int64_t till);

    // Applies the `rbs` part of a page. Returns the referenced standard segments and whether
    // anything changed.
    std::pair<NameSet, bool> UpdateRuleBasedSegments(std::vector<core::RuleBasedSegment> segments, std::int64_t till,
                                                     bool clear);

    // Stores a segment fetched for the first time, unless a newer copy is already stored.
    void PutSegment(const std::string& name, std::vector<std::string> keys, std::int64_t till);

    // Adds and removes keys of a segment. Returns true when the key set changed.
    bool UpdateSegment(const std::string& name, const std::vector<std::string>& added,
                       const std::vector<std::string>& removed, std::int64_t till);

    // Kills a flag locally unless storage or the flag is newer than the notification
    // (`KillLocally`).
    bool KillLocally(const std::string& name, const std::string& default_treatment, std::int64_t change_number);

    // Client-side mode: replaces both membership namespaces of `key` in one swap. A large-segment
    // change number lower than the stored one keeps the stored large memberships (the regular ones
    // are unversioned and always replaced). Returns the segment names whose membership changed.
    // Throws std::logic_error in server mode.
    NameSet ReplaceMemberships(const std::string& key, MembershipState next);

    // Client-side mode: forgets the memberships of `key`, so it is no longer evaluated. True when
    // there were some.
    bool RemoveMemberships(const std::string& key);

private:
    template <typename F>
    auto Modify(F&& f);

    FlagSetsFilter filter_;
    mutable std::mutex read_mutex_;
    std::mutex write_mutex_;
    std::shared_ptr<const Snapshot> current_;
};

}  // namespace split::runtime

#endif
