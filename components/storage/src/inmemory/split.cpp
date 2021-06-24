#include <iterator>
#include <splitio/components/storage/inmemory/split.hpp>
#include <splitio/components/models/matchers.hpp>

#include <algorithm>
#include <unordered_map>

namespace splitio {
namespace components {
namespace storage {

using locker = std::lock_guard<std::mutex>;

// InMemoryTrafficTypeStorage
bool InMemoryTrafficTypeStorage::exists(const std::string& traffic_type_name) const
{
    locker l{mutex_};
    return traffic_types_.find(traffic_type_name) != traffic_types_.end();
}

void InMemoryTrafficTypeStorage::inc(const std::string& traffic_type_name)
{
    locker l{mutex_};
    auto it{traffic_types_.find(traffic_type_name)};
    if (it != traffic_types_.end()) {
        it->second++;
    }
    traffic_types_[traffic_type_name] = 1;
}

void InMemoryTrafficTypeStorage::dec(const std::string& traffic_type_name)
{
    locker l{mutex_};
    auto it{traffic_types_.find(traffic_type_name)};
    if (it != traffic_types_.end()) {
        it->second--;
        if (it->second <= 0) {
            traffic_types_.erase(it);
        }
    }
}

SplitStorage::split_ptr_t InMemorySplitStorage::internal_get(const std::string& split_name) const
{
    locker l{mutex_};
    const auto it{splits_.find(split_name)};
    return (it != splits_.end()) ? it->second : SplitStorage::split_ptr_t{};
}

SplitStorage::split_ptr_t InMemorySplitStorage::get(const std::string& split_name) const
{
    return internal_get(split_name);
}

int64_t InMemorySplitStorage::change_number() const
{
    locker l{mutex_};
    return change_number_;
}

bool InMemorySplitStorage::traffic_type_exists(const std::string& name) const
{
    return tts_.exists(name);
}

std::vector<std::string> InMemorySplitStorage::get_names() const
{
    locker l{mutex_};
    std::vector<std::string> names;
    names.reserve(splits_.size());
    std::transform(splits_.begin(), splits_.end(), std::back_inserter(names),
            [](const InMemorySplitStorage::map_t::value_type& p) { return p.first; });
    return names;
}

std::vector<SplitStorage::split_ptr_t> InMemorySplitStorage::all() const
{
    locker l{mutex_};
    std::vector<SplitStorage::split_ptr_t> splits;
    splits.reserve(splits_.size());
    std::transform(splits_.begin(), splits_.end(), std::back_inserter(splits),
            [](const InMemorySplitStorage::map_t::value_type& p) { return p.second; });
    return splits;
}

std::vector<std::string> InMemorySplitStorage::get_segment_names() const
{
    using MatcherType = splitio::components::models::Matcher::Type;
    using InSegmentMatcher = splitio::components::models::InSegmentMatcher;
    locker l{mutex_};
    std::vector<std::string> segments;
    for (const auto& item : splits_) {
        for (const auto& condition : item.second->conditions()) {
            for (const auto& matcher: condition.matchers()) {
                if (matcher->type() == MatcherType::InSegment) {
                    const auto* as_segment_matcher{static_cast<InSegmentMatcher*>(matcher.get())};
                    segments.emplace_back(as_segment_matcher->segment_name());
                }
            }
        }
    }
    return segments;
}

std::unordered_map<std::string, const SplitStorage::split_ptr_t> InMemorySplitStorage::get_many(name_iterator_t begin, name_iterator_t end)
{
    std::unordered_map<std::string, const split_ptr_t> splits;
    while (begin != end) {
        auto split{internal_get(*begin)};
        if (split) {
            splits.emplace(*begin, std::move(split));
        }
        ++begin;
    }
    return splits;
}

void InMemorySplitStorage::update_from_ptrs(SplitStorage::split_ptr_iterator_t begin_add,  SplitStorage::split_ptr_iterator_t end_add,
        SplitStorage::split_ptr_iterator_t begin_del, SplitStorage::split_ptr_iterator_t end_del, int64_t cn)
{
    locker l{mutex_};

    // add/update active splits
    while (begin_add != end_add) {
        if (!(*begin_add)) {
            ++begin_add;
            continue;
        }

        const auto& name{(*begin_add)->name()};
        auto it{splits_.find(name)};
        if (it != splits_.end()) {
            tts_.dec(it->second->traffic_type());
        }

        tts_.inc((*begin_add)->traffic_type());
        splits_[name] = std::move(*begin_add);
        ++begin_add;
    }

    // remove archived splits
    while (begin_del != end_del) {
        if (!(*begin_del)) {
            ++begin_del;
            continue;
        }

        const auto& name{(*begin_del)->name()};
        auto it{splits_.find(name)};
        if (it != splits_.end()) {
            tts_.dec(it->second->traffic_type());
            splits_.erase(it);
        }
        ++begin_del;
    }
    change_number_ = cn;
}

void InMemorySplitStorage::update(SplitStorage::split_iterator_t begin_add, SplitStorage::split_iterator_t end_add,
            SplitStorage::split_iterator_t begin_del, SplitStorage::split_iterator_t end_del, int64_t cn)
{
    std::vector<SplitStorage::split_ptr_t> to_add;
    std::vector<SplitStorage::split_ptr_t> to_del;
    std::transform(std::make_move_iterator(begin_add), std::make_move_iterator(end_add), std::back_inserter(to_add),
        [](SplitStorage::split_t&& s) { return std::make_shared<SplitStorage::split_t>(std::move(s)); }
    );

    std::transform(std::make_move_iterator(begin_del), std::make_move_iterator(end_del), std::back_inserter(to_del),
        [](SplitStorage::split_t&& s) { return std::make_shared<SplitStorage::split_t>(std::move(s)); }
    );

    update_from_ptrs(to_add.begin(), to_add.end(), to_del.begin(), to_del.end(), cn);
}


} // namespace storage
} // namespace components
} // namespace splitio
