#ifndef SPLITIO_COMPONENTS_API_DTOS_CONDITION_HPP
#define SPLITIO_COMPONENTS_API_DTOS_CONDITION_HPP

#include <splitio/foundation/coreutil/expected.hpp>
#include <splitio/foundation/serialization/common.hpp>
#include <splitio/foundation/serialization/basic.hpp>

#include <splitio/components/models/condition.hpp>
#include <splitio/components/models/matchers.hpp>
#include <splitio/components/api/dtos/partition.hpp>
#include <splitio/components/api/dtos/matchers.hpp>

namespace splitio {
namespace components {
namespace api {
namespace dtos {

template<typename Serializer, template<typename> class CreationPolicy>
class ConditionMapper
{
    using Condition = splitio::components::models::Condition;

    public:
    using mapped_t      = Condition;
    using creator_t     = CreationPolicy<mapped_t>;
    using return_t      = typename creator_t::return_t;
    using reference_t   = typename Serializer::reference_t;
    using iterator_t    = typename Serializer::iterator_t;
    using result_t      = typename Serializer::template Result<return_t>;
    using no_result_t   = typename Serializer::NoResult;
    using Error         = typename Serializer::Error;

    static result_t from_reference(reference_t ref)
    {
        auto label_e{ref.template get_key_as<std::string>("label")};
        auto type_e{ref.template get_key_as<std::string>("conditionType")
            .map([](const std::string& s) { return parse_type(s); })};
        if (!label_e.has_result() || !type_e.has_result()) return no_result_t{Error::DeserializationError};

        auto combiner_e{ref.get_key("matcherGroup")
            .map([](iterator_t&& it) { return (*it).template get_key_as<std::string>("combiner"); })
            .map([](std::string&& s) { return parse_combiner(s); })};
        if (!combiner_e.has_result()) return no_result_t{Error::DeserializationError};

        using matcher_mapper = MatcherMapper<Serializer>;
        using matcher_array_mapper = foundation::serialization::ArrayMapper<matcher_mapper, Serializer>;
        auto matchers_e{ref.get_key("matcherGroup")
            .map([](iterator_t&& it) { return (*it).get_key("matchers"); })
            .map([](iterator_t&& it) { return matcher_array_mapper::from_reference(*it); })};
        if (!matchers_e.has_result()) return no_result_t{Error::DeserializationError};

        using partition_mapper = PartitionMapper<Serializer, foundation::serialization::policies::Value>;
        using partition_array_mapper = foundation::serialization::ArrayMapper<partition_mapper, Serializer>;
        auto partitions_e{ref.get_key("partitions")
            .map([](iterator_t&& it) { return partition_array_mapper::from_reference(*it); })};
        if (!partitions_e.has_result()) return no_result_t{Error::DeserializationError};

        auto type{type_e.result()};
        auto combiner{combiner_e.result()};
        auto&& label{label_e.result()};
        auto&& matchers{matchers_e.result()};
        auto&& partitions{partitions_e.result()};

        return result_t{Condition{type, combiner, std::move(label), std::move(matchers), std::move(partitions)}};
    }

    static foundation::coreutil::Expected<Condition::Type, bool> parse_type(const std::string& type_str)
    {
        if (type_str == "WHITELIST") return Condition::Type::Whitelist;
        if (type_str == "ROLLOUT") return Condition::Type::Rollout;
        return foundation::coreutil::Unexpected<bool>{false};
    }

    static foundation::coreutil::Expected<Condition::Combiner, bool> parse_combiner(const std::string& combiner_str)
    {
        if (combiner_str == "AND") return Condition::Combiner::And;
        return foundation::coreutil::Unexpected<bool>{false};
    }

};

} // namespace dtos
} // namespace api
} // namespace components
} // namespace splitio

#endif
