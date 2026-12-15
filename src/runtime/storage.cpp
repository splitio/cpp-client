#include "runtime/storage.hpp"

#include <algorithm>
#include <iterator>
#include <stdexcept>
#include <variant>

namespace split::runtime {

namespace {

void Collect(NameSet& out, const std::vector<core::Condition>& conditions) {
    for (const auto& condition : conditions) {
        for (const auto& matcher : condition.matchers) {
            if (const auto* s = std::get_if<core::kind::InSegment>(&matcher.kind)) out.insert(s->segment);
        }
    }
}

// An update older than what is stored. `-1` is always applied: localhost files use it to force a
// reload, and the remote API only returns it when nothing exists yet.
bool Stale(std::int64_t stored, std::int64_t till) { return till != -1 && till < stored; }

}  // namespace

NameSet SegmentNames(const core::Flag& flag) {
    NameSet out;
    Collect(out, flag.conditions);
    return out;
}

NameSet SegmentNames(const core::RuleBasedSegment& segment) {
    NameSet out;
    Collect(out, segment.conditions);
    for (const auto& excluded : segment.excluded_segments) {
        if (excluded.kind == core::ExcludedSegmentType::kStandard) out.insert(excluded.name);
    }
    return out;
}

FlagSetsFilter::FlagSetsFilter(const std::vector<std::string>& sets) {
    for (const auto& s : sets) {
        if (!s.empty()) sets_.insert(s);
    }
}

bool FlagSetsFilter::SetExists(const std::string& set) const { return !ShouldFilter() || sets_.count(set) > 0; }

bool FlagSetsFilter::Intersects(const core::StringSet& sets) const {
    if (!ShouldFilter()) return true;
    return std::any_of(sets.begin(), sets.end(), [&](const std::string& s) { return sets_.count(s) > 0; });
}

std::optional<std::string> FlagSetsFilter::QueryValue() const {
    if (!ShouldFilter()) return std::nullopt;
    std::string out;
    for (const auto& s : sets_) {
        if (!out.empty()) out += ',';
        out += s;
    }
    return out;
}

std::optional<std::int64_t> Snapshot::SegmentChangeNumber(const std::string& name) const {
    const auto it = segments_.find(name);
    if (it == segments_.end()) return std::nullopt;
    return it->second->change_number;
}

std::vector<std::string> Snapshot::FlagNames() const {
    std::vector<std::string> names;
    names.reserve(flags_.size());
    for (const auto& entry : flags_) names.push_back(entry.first);
    std::sort(names.begin(), names.end());
    return names;
}

std::size_t Snapshot::SegmentKeyCount() const {
    std::size_t n = 0;
    for (const auto& entry : segments_) n += entry.second->keys.size();
    return n;
}

NameSet Snapshot::ReferencedSegmentNames() const {
    NameSet out;
    for (const auto& entry : flags_) Collect(out, entry.second->conditions);
    for (const auto& entry : rule_based_segments_) {
        const NameSet names = SegmentNames(*entry.second);
        out.insert(names.begin(), names.end());
    }
    return out;
}

const core::Flag* Snapshot::flag(std::string_view name) const {
    const auto it = flags_.find(std::string(name));
    return it == flags_.end() ? nullptr : it->second.get();
}

const core::RuleBasedSegment* Snapshot::rule_based_segment(std::string_view name) const {
    const auto it = rule_based_segments_.find(std::string(name));
    return it == rule_based_segments_.end() ? nullptr : it->second.get();
}

const MembershipState& Snapshot::memberships(const std::string& key) const {
    static const MembershipState empty;
    const auto it = memberships_.find(key);
    return it == memberships_.end() ? empty : *it->second;
}

bool Snapshot::SegmentContains(std::string_view segment, std::string_view key) const {
    if (client_side_) {
        const auto it = memberships_.find(std::string(key));
        if (it == memberships_.end()) throw std::runtime_error("segment membership requested for a key not served");
        return it->second->segments.count(std::string(segment)) > 0;
    }
    const auto it = segments_.find(std::string(segment));
    return it != segments_.end() && it->second->keys.count(std::string(key)) > 0;
}

bool Snapshot::LargeSegmentContains(std::string_view segment, std::string_view key) const {
    if (!client_side_) throw std::runtime_error("large segments are not supported in server-side mode");
    const auto it = memberships_.find(std::string(key));
    if (it == memberships_.end()) throw std::runtime_error("large segment membership requested for a key not served");
    return it->second->large_segments.count(std::string(segment)) > 0;
}

std::vector<std::string> Snapshot::FlagNamesBySets(const std::vector<std::string>& flag_sets) const {
    NameSet names;
    for (const auto& set : flag_sets) {
        const auto it = flag_sets_.find(set);
        if (it != flag_sets_.end()) names.insert(it->second.begin(), it->second.end());
    }
    return {names.begin(), names.end()};
}

bool Snapshot::TrafficTypeExists(std::string_view traffic_type) const {
    return traffic_types_.count(std::string(traffic_type)) > 0;
}

void Snapshot::PutFlag(std::shared_ptr<const core::Flag> flag) {
    RemoveFlag(flag->name);
    ++traffic_types_[flag->traffic_type_name];
    for (const auto& set : flag->sets) flag_sets_[set].insert(flag->name);
    const std::string name = flag->name;
    flags_.emplace(name, std::move(flag));
}

bool Snapshot::RemoveFlag(const std::string& name) {
    const auto it = flags_.find(name);
    if (it == flags_.end()) return false;
    const std::shared_ptr<const core::Flag> old = it->second;
    flags_.erase(it);
    const auto tt = traffic_types_.find(old->traffic_type_name);
    if (tt != traffic_types_.end() && --tt->second == 0) traffic_types_.erase(tt);
    for (const auto& set : old->sets) {
        const auto fs = flag_sets_.find(set);
        if (fs == flag_sets_.end()) continue;
        fs->second.erase(name);
        if (fs->second.empty()) flag_sets_.erase(fs);
    }
    return true;
}

InMemoryStorage::InMemoryStorage(FlagSetsFilter filter, bool client_side) : filter_(std::move(filter)) {
    auto initial = std::make_shared<Snapshot>();
    initial->client_side_ = client_side;
    current_ = std::move(initial);
}

std::shared_ptr<const Snapshot> InMemoryStorage::snapshot() const {
    std::lock_guard<std::mutex> lock(read_mutex_);
    return current_;
}

template <typename F>
auto InMemoryStorage::Modify(F&& f) {
    std::lock_guard<std::mutex> writer(write_mutex_);
    auto next = std::make_shared<Snapshot>(*snapshot());
    auto result = f(*next);
    std::lock_guard<std::mutex> lock(read_mutex_);
    current_ = std::move(next);
    return result;
}

std::pair<NameSet, NameSet> InMemoryStorage::UpdateFlags(std::vector<core::Flag> flags, std::int64_t till, bool clear) {
    return Modify([&](Snapshot& s) {
        NameSet changed;
        NameSet segments;
        if (!clear && Stale(s.flag_change_number_, till))
            return std::make_pair(std::move(segments), std::move(changed));
        if (clear) {
            for (const auto& name : s.FlagNames()) {
                s.RemoveFlag(name);
                changed.insert(name);
            }
            s.local_kills_.clear();
        }
        for (auto& flag : flags) {
            const auto kill = s.local_kills_.find(flag.name);
            if (kill != s.local_kills_.end()) {
                if (flag.change_number < kill->second) continue;
                s.local_kills_.erase(kill);
            }
            if (flag.status == core::Status::kActive && filter_.Intersects(flag.sets)) {
                const NameSet names = SegmentNames(flag);
                segments.insert(names.begin(), names.end());
                changed.insert(flag.name);
                s.PutFlag(std::make_shared<const core::Flag>(std::move(flag)));
            } else if (s.RemoveFlag(flag.name)) {
                changed.insert(flag.name);
            }
        }
        s.flag_change_number_ = till;
        for (auto it = s.local_kills_.begin(); it != s.local_kills_.end();) {
            it = it->second < till ? s.local_kills_.erase(it) : std::next(it);
        }
        return std::make_pair(std::move(segments), std::move(changed));
    });
}

NameSet InMemoryStorage::ReplaceFlags(std::vector<core::Flag> flags, std::int64_t till) {
    return Modify([&](Snapshot& s) {
        NameSet changed;
        NameSet keep;
        for (const auto& f : flags) keep.insert(f.name);
        for (const auto& name : s.FlagNames()) {
            if (keep.count(name) == 0) {
                s.RemoveFlag(name);
                changed.insert(name);
            }
        }
        for (auto& flag : flags) {
            changed.insert(flag.name);
            s.PutFlag(std::make_shared<const core::Flag>(std::move(flag)));
        }
        s.flag_change_number_ = till;
        return changed;
    });
}

std::pair<NameSet, bool> InMemoryStorage::UpdateRuleBasedSegments(std::vector<core::RuleBasedSegment> segments,
                                                                  std::int64_t till, bool clear) {
    return Modify([&](Snapshot& s) {
        NameSet referenced;
        if (!clear && Stale(s.rbs_change_number_, till)) return std::make_pair(std::move(referenced), false);
        bool changed = clear && !s.rule_based_segments_.empty();
        if (clear) s.rule_based_segments_.clear();
        for (auto& rbs : segments) {
            if (rbs.status == core::Status::kActive) {
                const NameSet names = SegmentNames(rbs);
                referenced.insert(names.begin(), names.end());
                const std::string name = rbs.name;
                s.rule_based_segments_[name] = std::make_shared<const core::RuleBasedSegment>(std::move(rbs));
                changed = true;
            } else {
                changed |= s.rule_based_segments_.erase(rbs.name) > 0;
            }
        }
        s.rbs_change_number_ = till;
        return std::make_pair(std::move(referenced), changed);
    });
}

void InMemoryStorage::PutSegment(const std::string& name, std::vector<std::string> keys, std::int64_t till) {
    Modify([&](Snapshot& s) {
        const auto it = s.segments_.find(name);
        if (it != s.segments_.end() && it->second->change_number > till) return false;
        auto segment = std::make_shared<Segment>();
        segment->keys.insert(std::make_move_iterator(keys.begin()), std::make_move_iterator(keys.end()));
        segment->change_number = till;
        s.segments_[name] = std::move(segment);
        return true;
    });
}

bool InMemoryStorage::UpdateSegment(const std::string& name, const std::vector<std::string>& added,
                                    const std::vector<std::string>& removed, std::int64_t till) {
    return Modify([&](Snapshot& s) {
        const auto it = s.segments_.find(name);
        if (it != s.segments_.end() && Stale(it->second->change_number, till)) return false;
        auto segment = it == s.segments_.end() ? std::make_shared<Segment>() : std::make_shared<Segment>(*it->second);
        bool changed = false;
        for (const auto& key : removed) changed |= segment->keys.erase(key) > 0;
        for (const auto& key : added) changed |= segment->keys.insert(key).second;
        segment->change_number = till;
        s.segments_[name] = std::move(segment);
        return changed;
    });
}

bool InMemoryStorage::KillLocally(const std::string& name, const std::string& default_treatment,
                                  std::int64_t change_number) {
    return Modify([&](Snapshot& s) {
        if (s.flag_change_number_ > change_number) return false;
        const auto it = s.flags_.find(name);
        if (it == s.flags_.end() || it->second->change_number > change_number) return false;
        auto killed = std::make_shared<core::Flag>(*it->second);
        killed->killed = true;
        killed->default_treatment = default_treatment;
        killed->change_number = change_number;
        s.PutFlag(std::move(killed));
        s.local_kills_[name] = change_number;
        return true;
    });
}

NameSet InMemoryStorage::ReplaceMemberships(const std::string& key, MembershipState next) {
    return Modify([&](Snapshot& s) {
        if (!s.client_side_) throw std::logic_error("memberships are only stored in client-side mode");
        const auto stored = s.memberships_.find(key);
        const MembershipState& old = s.memberships(key);
        const auto& old_cn = old.large_segments_change_number;
        const auto& new_cn = next.large_segments_change_number;
        if (stored != s.memberships_.end() && old_cn && (!new_cn || *new_cn < *old_cn)) {
            next.large_segments = old.large_segments;
            next.large_segments_change_number = old_cn;
        }
        NameSet changed;
        std::set_symmetric_difference(old.segments.begin(), old.segments.end(), next.segments.begin(),
                                      next.segments.end(), std::inserter(changed, changed.end()));
        std::set_symmetric_difference(old.large_segments.begin(), old.large_segments.end(), next.large_segments.begin(),
                                      next.large_segments.end(), std::inserter(changed, changed.end()));
        s.memberships_[key] = std::make_shared<const MembershipState>(std::move(next));
        return changed;
    });
}

bool InMemoryStorage::RemoveMemberships(const std::string& key) {
    return Modify([&](Snapshot& s) { return s.memberships_.erase(key) > 0; });
}

}  // namespace split::runtime
