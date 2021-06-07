#ifndef SPLITIO_COMPONENTS_API_DTOS_SPLIT_HPP
#define SPLITIO_COMPONENTS_API_DTOS_SPLIT_HPP

#include <string>
#include <vector>
#include <map>

#include <splitio/foundation/coreutil/expected.hpp>
#include <splitio/foundation/serialization/common.hpp>
#include <splitio/components/models/split.hpp>
#include <splitio/components/models/condition.hpp>
#include <splitio/components/api/dtos/condition.hpp>

namespace splitio {
namespace components {
namespace api {
namespace dtos {

template<typename Serializer, template<typename> class CreationPolicy>
class SplitMapper
{
    using Split = splitio::components::models::Split;

    public:
    using mapped_t      = Split;
    using creator_t     = CreationPolicy<mapped_t>;
    using return_t      = typename creator_t::return_t;
    using reference_t   = typename Serializer::reference_t;
    using iterator_t    = typename Serializer::iterator_t;
    using result_t      = typename Serializer::template Result<return_t>;
    using no_result_t   = typename Serializer::NoResult;
    using Error         = typename Serializer::Error;

    static result_t from_reference(reference_t ref)
    {


        using condition_mapper = ConditionMapper<Serializer, foundation::serialization::policies::Value>;
        using cond_aray_mapper = foundation::serialization::ArrayMapper<condition_mapper, Serializer>;
        using string_mapper = foundation::serialization::StringMapper<Serializer>;
        using configs_mapper = foundation::serialization::AssociativeArrayMapper<string_mapper, Serializer>;

        using splitio::foundation::coreutil::if_all;
        result_t res{no_result_t{Error::DeserializationError}};
        
        // properties with default/fallback values
        auto traffic_allocation{ref.template get_key_as<int64_t>("trafficAllocation").result_or(100)};
        auto traffic_allocation_seed{ref.template get_key_as<int64_t>("trafficAllocationSeed").result_or(0)};
        auto status{ref.template get_key_as<std::string>("status")
            .map([](const std::string& s) { return parse_status(s); })
            .result_or(Split::Status::Archived)};
        auto algo{ref.template get_key_as<int64_t>("algo")
            .map([](int64_t i) { return parse_algo(i); })
            .result_or(Split::BucketingAlgorithm::Murmur)};
        auto configs{ref.get_key("configurations")
            .map([](iterator_t&& it) { return configs_mapper::from_reference(*it); })
            .result_or(Split::configs_t{})};

        // mandatory properties handling
        if_all(
            [algo, &res, traffic_allocation, traffic_allocation_seed, &configs, status]
            (std::string name, int64_t seed, bool killed, std::string default_treatment, //NOLINT
             std::string traffic_type,  int64_t change_number, std::vector<models::Condition> conditions) {//typename cond_aray_mapper::mapped_t&& conditions) { //NOLINT

                res = result_t{Split{
                    std::move(name), change_number, std::move(traffic_type), status, killed, std::move(default_treatment),
                    algo, seed, traffic_allocation, traffic_allocation_seed, std::move(configs), std::move(conditions)
                }};
            },
            ref.template get_key_as<std::string>("name"),
            ref.template get_key_as<int64_t>("seed"),
            ref.template get_key_as<bool>("killed"),
            ref.template get_key_as<std::string>("defaultTreatment"),
            ref.template get_key_as<std::string>("trafficTypeName"),
            ref.template get_key_as<int64_t>("changeNumber"),
            ref.get_key("conditions").map([](iterator_t&& it) { return cond_aray_mapper::from_reference(*it); })
        );
        return res;
    }

    static foundation::coreutil::Expected<Split::BucketingAlgorithm, bool> parse_algo(int64_t algo_int)
    {
        switch (algo_int) {
            case 1: return Split::BucketingAlgorithm::Legacy;
            case 2: return Split::BucketingAlgorithm::Murmur;
            default: return foundation::coreutil::Unexpected<bool>{false};
        }
    }

    static foundation::coreutil::Expected<Split::Status, bool> parse_status(const std::string& status_str)
    {
        if (status_str == "ACTIVE") return Split::Status::Active;
        if (status_str == "ARCHIVED") return Split::Status::Archived;
        return foundation::coreutil::Unexpected<bool>{false};
    }
};



} // namespace dtos
} // namespace api
} // namespace components
} // namespace splitio

#endif
