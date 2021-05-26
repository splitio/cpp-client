#ifndef SPLITIO_COMPONENTS_API_DTOS_CONDITION_HPP
#define SPLITIO_COMPONENTS_API_DTOS_CONDITION_HPP

#include "splitio/components/models/matchers.hpp"
#include <splitio/foundation/coreutil/expected.hpp>

#include <splitio/components/models/condition.hpp>
#include <splitio/components/api/dtos/common.hpp>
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
    using document_t    = typename Serializer::document_t;
    using result_t      = typename Serializer::template Result<return_t>;
    using no_result_t   = typename Serializer::NoResult;
    using Error         = typename Serializer::Error;

    static result_t from_document(document_t document)
    {
        auto mgroup_e{document.get_document("matcherGroup")};
        if (!mgroup_e.has_result()) return no_result_t{Error::DeserializationError};

        auto matchers_begin_e{mgroup_e.result().begin("matchers")};
        auto matchers_end_e{mgroup_e.result().end("matchers")};

        auto partition_begin_e{document.begin("partitions")};
        auto partition_end_e{document.end("partitions")};

        auto combiner_e{mgroup_e.result().get_string("combiner")};
        auto label_e{document.get_string("label")};
        auto type_e{document.get_string("conditionType")};

        if (!label_e.has_result() || !type_e.has_result() || !combiner_e.has_result()
                || !partition_begin_e.has_result() || !partition_end_e.has_result()
                || !matchers_begin_e.has_result() || !matchers_end_e.has_result()) 
            return no_result_t{Error::DeserializationError};

        auto& label{label_e.result()};
        auto type{parse_type(type_e.result())};
        auto combiner{parse_combiner(combiner_e.result())};
        if (!type.has_result() || !combiner.has_result()) {
            return no_result_t{Error::DeserializationError};
        }

        // Parse partitions
        using partition_mapper = PartitionMapper<Serializer, CreationPolicy>;
        std::vector<Partition> partitions;
        auto p_begin{partition_begin_e.result()};
        auto p_end{partition_end_e.result()};
        while (p_begin != p_end) {
            auto doc{(*p_begin).as_document()};
            if (!doc.has_result()) return no_result_t{Error::DeserializationError};
            auto parsed{partition_mapper::from_document(std::move(doc.result()))};
            if (!parsed.has_result()) return no_result_t{Error::DeserializationError};
            partitions.push_back(std::move(parsed.result()));
            ++p_begin;
        }

        // Parse matchers
        using matcher_mapper = MatcherMapper<Serializer, policies::PolimorphicUniquePointer>;
        std::vector<typename policies::PolimorphicUniquePointer<models::Matcher>::return_t> matchers;
        auto m_begin{matchers_begin_e.result()};
        auto m_end{matchers_end_e.result()};
        while (m_begin != m_end) {
            auto doc{(*m_begin).as_document()};
            if (!doc.has_result()) return no_result_t{Error::DeserializationError};
            auto parsed{matcher_mapper::from_document(std::move(doc.result()))};
            if (!parsed.has_result()) return no_result_t{Error::DeserializationError};
            matchers.push_back(std::move(parsed.result()));
            ++m_begin;
        }

        return result_t{Condition{type.result(), combiner.result(), std::move(label),
            std::move(matchers), std::move(partitions)}};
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
