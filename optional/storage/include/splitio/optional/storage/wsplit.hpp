#ifndef SPLITIO_COMPONENTS_STORAGE_WRAPPED_SPLIT_HPP
#define SPLITIO_COMPONENTS_STORAGE_WRAPPED_SPLIT_HPP

#include "splitio/components/models/matchers.hpp"
#include "splitio/foundation/serialization/common.hpp"
#include <iterator>
#include <memory>
#include <string>
#include <vector>
#include <mutex>
#include <unordered_map>
#include <map>
#include <sstream>

#include <splitio/foundation/backports/string_view.hpp>
#include <splitio/foundation/serialization/json.hpp>
#include <splitio/foundation/serialization/basic.hpp>
#include <splitio/components/models/split.hpp>
#include <splitio/components/api/dtos/split.hpp>
#include <splitio/components/storage/split.hpp>


namespace splitio {
namespace components {
namespace storage {

namespace detail {

class DefaultKeySet
{
    public:
    static inline std::string split(const std::string& split)
    {
        return with_prefix(Split, split);
    }

    static inline std::string traffic_type(const std::string& tt)
    {
        return with_prefix(TrafficType, tt);
    }
    const static inline std::string& split_names();
    const static inline std::string& change_number();

    private:
    using sv = splitio::foundation::backports::string_view;

#define SVC(m) (m), (sizeof(m))
    constexpr static const sv Split{SVC("SPLIT")};
    constexpr static const sv TrafficType{SVC("TRAFFIC_TYPE")};
    constexpr static const sv SplitChangeNumber{SVC("SPLIT_CHANGE_NUMBER")};
#undef SVC

    inline static std::string with_prefix(sv prefix, const std::string& suffix)
    {
        std::stringstream ss;
        ss << prefix << '.' << suffix;
        return ss.str();
    }
};


template<typename Serializer>
class DefaultMappers
{
    private:
    template<typename Key, typename Value>
    using UnorderedMap = std::unordered_map<Key, Value>;

    public:
    using IntMapper = foundation::serialization::IntMapper<Serializer>;
    using StringMapper = foundation::serialization::StringMapper<Serializer>;
    using StringArrayMapper = foundation::serialization::ArrayMapper<StringMapper, Serializer>;
    using SplitMapper = api::dtos::SplitMapper<Serializer, foundation::serialization::policies::Value>;
    using SplitArrayMapper = foundation::serialization::ArrayMapper<SplitMapper, Serializer>;
    using NameToSplitMapper = foundation::serialization::AssociativeArrayMapper<SplitMapper, Serializer, UnorderedMap>;
};


template<template<typename...> class Container = std::map, typename Iterator>
Container<std::string, SplitStorage::split_ptr_t> to_split_map(Iterator begin, Iterator end)
{
   Container<std::string, SplitStorage::split_ptr_t> to_ret;
    std::transform(begin, end, std::inserter(to_ret, to_ret.end()), [](SplitStorage::split_ptr_t&& s) {
        auto name{s->name()}; // make a copy prior to moving into the pair
        return std::make_pair(std::move(name), std::move(s));
    });
    return to_ret;
}

} // namespace detail

template<
    typename Wrapper, 
    typename Serializer = foundation::serialization::json::Serializer,
    typename KeySet = detail::DefaultKeySet,
    template<typename> class Mappers = detail::DefaultMappers
>
class WrappedSplitStorage : public SplitStorage
{
    using mappers_ = Mappers<Serializer>;

    public:
    WrappedSplitStorage() = default;
    ~WrappedSplitStorage() override = default;
    WrappedSplitStorage(const WrappedSplitStorage&) = delete;
    WrappedSplitStorage& operator=(const WrappedSplitStorage&) = delete;
    WrappedSplitStorage(WrappedSplitStorage&&) noexcept = delete;
    WrappedSplitStorage& operator=(WrappedSplitStorage&&) noexcept = delete;

    split_ptr_t get(const std::string& split_name) const override
    {
        auto json{wrapper_.get(KeySet::split(split_name))};
        auto parsed{Serializer::parse<mappers_::SplitMaper>(json)};
        return parsed.has_result() ? parsed.result() : split_ptr_t{};
    }

    int64_t change_number() const override
    {
        auto json{wrapper_.get(KeySet::change_number())};
        auto parsed{Serializer::parse<mappers_::IntMapper>(json)};
        return parsed.has_result() ? parsed.result() : -1;
    }

    bool traffic_type_exists(const std::string& name) const override
    {
        auto json{wrapper_.get(KeySet::traffic_type(name))};
        auto parsed{Serializer::parse<mappers_::InMapper>(json)};
        return parsed.has_result() && parsed.result() > 0;
    }
        
    std::vector<std::string> get_names() const override
    {
        auto json{wrapper_.get_keys_by_pefix(KeySet::split_prefix)};
        auto parsed{Serializer::parse<mappers_::StringArrayMapper>(json)};
        return parsed.has_result() ? parsed.result() : std::vector<std::string>{};
    }

    std::vector<split_ptr_t> all() const override
    {
        auto json{wrapper_.get_by_pefix(KeySet::split_prefix)};
        auto parsed{Serializer::parse<mappers_::SplitArrayMapper>(json)};
        return parsed.has_result() ? parsed.result() : std::vector<split_ptr_t>{};
    }

    // TODO(mredolatti): Move this crap to the split/conditions models logic
    std::vector<std::string> get_segment_names() const override
    {
        std::vector<std::string> result;
        const auto all_splits{all()};
        for (const auto& sp : all_splits) {
            for (const auto& condition : sp->conditions()) {
                for (const auto& matcher: condition.matchers()) {
                    if (matcher.type() == models::Matcher::Type::InSegment) {
                        const auto* sm{static_cast<const models::InSegmentMatcher*>(matcher)};
                        result.push_back(sm->segment_name());
                    }
                }
            }
        }
        return result;
    }

    // TODO(mredolatti): rename to fetch name
    std::unordered_map<std::string, const split_ptr_t> get_many(name_iterator_t begin, name_iterator_t end) override
    {
        std::vector<std::string> names(begin, end);
        auto names_json_e{Serializer::serialize<mappers_::StringArrayMapper>(names)};
        if (!names_json_e.has_result()) {
            // TODO(mredolatti): Log!
            return std::unordered_map<std::string, const split_ptr_t>{};
        }

        auto& names_json{names_json_e.result()};
        auto jsons{wrapper_.get_many(names_json)};
        auto parsed{Serializer::parse<mappers_::NameToSplitMapper>(jsons)};
        return parsed.has_result() ? parsed.result() : std::unordered_map<std::string, split_ptr_t>{};
    }

    void update_from_ptrs(split_ptr_iterator_t begin_add,  split_ptr_iterator_t end_add,
            split_ptr_iterator_t begin_del, split_ptr_iterator_t end_del, int64_t cn) override
    {
        std::map<std::string, int64_t> tts;

        std::map<std::string, SplitStorage::split_ptr_t> to_add;
        std::transform(begin_add, end_add, std::inserter(to_add, to_add.end()), [&tts](SplitStorage::split_ptr_t&& s) {
            auto name{s->name()}; // make a copy prior to moving into the pair
            tts[s->traffic_type()]++;
            return std::make_pair(std::move(name), std::move(s));
        });

        std::vector<std::string> to_del;
        std::transform(begin_del, end_del, std::back_inserter(to_del), [&tts](split_ptr_t&& s) {
            tts[s->traffic_type()]--;
            return s->name();
        });

        auto to_add_e{Serializer::serialize<mappers_::NameToSplitMapper>(to_add)};
        auto to_del_e{Serializer::serialize<mappers_::StringArrayMapper>(to_del)};
        auto cn_e{Serializer::serialize<mappers_::IntMapper>(cn)};
        if (!cn_e.has_result() || !to_add_e.has_result()) return;

        wrapper_.set_many(to_add_e.result());
        wrapper_.del_many(to_del_e.result());
        for (const auto& tt : tts) {
            wrapper_.incr(tt.first, tt.second);
        };
    }

    private:
    Wrapper wrapper_;
};

} // namespace storage
} // namespace components
} // namespace splitio

#endif
