#ifndef SPLITIO_COMPONENTS_API_DTOS_SPLIT_HPP
#define SPLITIO_COMPONENTS_API_DTOS_SPLIT_HPP

#include "splitio/components/models/condition.hpp"
#include <string>
#include <vector>
#include <map>

#include <splitio/components/models/split.hpp>
#include <splitio/components/api/dtos/common.hpp>
#include <splitio/components/api/dtos/condition.hpp>
#include <splitio/foundation/coreutil/expected.hpp>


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
    using document_t    = typename Serializer::document_t;
    using result_t      = typename Serializer::template Result<return_t>;
    using no_result_t   = typename Serializer::NoResult;
    using Error         = typename Serializer::Error;



    static result_t from_document(document_t document)
    {

        using splitio::foundation::coreutil::if_all;
        using Iterator = typename document_t::Iterator;
        result_t res{no_result_t{Error::DeserializationError}};
        

        // nullable properties
        auto algo{document.get_int("algo").result_or(1)};
        auto traffic_allocation{document.get_int("trafficAllocation").result_or(100)};
        auto traffic_allocation_seed{document.get_int("trafficAllocationSeed").result_or(0)};
        auto config_begin{document.begin("configurations")};
        auto config_end{document.end("configurations")};

        // mandatory properties handling
        if_all(
            [algo, &res, traffic_allocation, traffic_allocation_seed, config_begin, config_end]
            (std::string name, int64_t seed, bool killed, std::string default_treatment, //NOLINT
             std::string traffic_type,  std::string status, int64_t change_number,       //NOLINT
             Iterator conds_begin, Iterator conds_end) {

                using models::Condition;
                using condition_mapper = splitio::components::api::dtos::ConditionMapper<
                    Serializer, 
                    splitio::components::api::dtos::policies::Value>;

                std::vector<Condition> conditions;
                while (conds_begin != conds_end) {
                    auto doc{(*conds_begin).as_document()};
                    if (!doc.has_result()) return;
                    auto parsed{condition_mapper::from_document(std::move(doc.result()))};
                    if (!parsed.has_result()) return;
                    conditions.push_back(std::move(parsed.result()));
                    ++conds_begin;
                }

                Split::configs_t configs;
                if (config_begin.has_result() && config_end.has_result()) {
                    using it_type = typename Serializer::document_t::Iterator::Type;
                    auto cfgb{config_begin.result()};
                    auto cfge{config_end.result()};
                    if ((*cfgb).iterable_type() != it_type::Object || (*cfge).iterable_type() != it_type::Object) return;

                    while (cfgb != cfge) {
                        auto key{(*cfgb).key()};
                        auto value{(*cfgb).as_string()};
                        if (!key.has_result() || !value.has_result()) return;
                        configs.insert(Split::configs_t::value_type{
                                std::move(key.result()), std::move(value.result())
                        });
                        ++cfgb;
                    }
                }

                res = result_t{Split{
                    std::move(name), change_number, std::move(traffic_type), parse_status(status).result_or(Split::Status::Archived),
                        killed, std::move(default_treatment), parse_algo(algo).result_or(Split::BucketingAlgorithm::Legacy), seed,
                        traffic_allocation, traffic_allocation_seed, std::move(configs), std::move(conditions)}};
            },
            document.get_string("name"),
            document.get_int("seed"),
            document.get_bool("killed"),
            document.get_string("defaultTreatment"),
            document.get_string("trafficTypeName"),
            document.get_string("status"),
            document.get_int("changeNumber"),
            document.begin("conditions"),
            document.end("conditions")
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
