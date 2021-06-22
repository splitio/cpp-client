#ifndef SPLITIO_COMPONENTS_API_DTOS_SPLIT_CHANGES_HPP
#define SPLITIO_COMPONENTS_API_DTOS_SPLIT_CHANGES_HPP

#include <splitio/foundation/serialization/basic.hpp>
#include <splitio/foundation/serialization/common.hpp>
#include <splitio/components/models/split.hpp>
#include <splitio/components/api/dtos/split.hpp>

namespace splitio {
namespace components {
namespace api {
namespace dtos {

class SplitChangesDTO
{
    public:
    using splits_t = std::vector<models::Split>;
    SplitChangesDTO(splits_t&& splits, int64_t since, int64_t till);

    splits_t& splits();
    int64_t since() const;
    int64_t till() const;
    
    private:
    splits_t splits_;
    int64_t since_;
    int64_t till_;
};

template<typename Serializer, template<typename> class CreationPolicy>
class SplitChangesMapper
{
    using Split = splitio::components::models::Split;
    SPLITIO_ENABLE_SERIALIZATION_TRAITS(SplitChangesDTO, Serializer, CreationPolicy)

    public:
    static result_t from_reference(reference_t ref)
    {
        using split_mapper = components::api::dtos::SplitMapper<Serializer, foundation::serialization::policies::Value>;
        using split_array_mapper = foundation::serialization::ArrayMapper<split_mapper, Serializer>;

        auto since{ref.template get_key_as<int64_t>("since")};
        auto till{ref.template get_key_as<int64_t>("till")};
        if (!since.has_result() || !till.has_result()) return no_result_t{error_t::DeserializationError};

        auto splits{ref.get_key("splits")
            .map([](iterator_t&& it) { return split_array_mapper::from_reference(*it); })};
        if (!splits.has_result()) return no_result_t{error_t::DeserializationError};

        return result_t{SplitChangesDTO{std::move(splits.result()), since.result(), till.result()}};
    }
};


} // namespace dtos
} // namespace api
} // namespace components
} // namespace splitio

#endif
