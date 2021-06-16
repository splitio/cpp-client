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

    public:
    using mapped_t      = SplitChangesDTO;
    using creator_t     = CreationPolicy<mapped_t>;
    using return_t      = typename creator_t::return_t;
    using reference_t   = typename Serializer::reference_t;
    using iterator_t    = typename Serializer::iterator_t;
    using result_t      = typename Serializer::template Result<return_t>;
    using no_result_t   = typename Serializer::NoResult;
    using Error         = typename Serializer::Error;

    static result_t from_reference(reference_t ref)
    {
        using split_mapper = components::api::dtos::SplitMapper<Serializer, foundation::serialization::policies::Value>;
        using split_array_mapper = foundation::serialization::ArrayMapper<split_mapper, Serializer>;

        auto since{ref.template get_key_as<int64_t>("since")};
        auto till{ref.template get_key_as<int64_t>("till")};
        if (!since.has_result() || !till.has_result()) return no_result_t{Error::DeserializationError};

        auto splits{ref.get_key("splits")
            .map([](iterator_t&& it) { return split_array_mapper::from_reference(*it); })};
        if (!splits.has_result()) return no_result_t{Error::DeserializationError};

        return result_t{SplitChangesDTO{std::move(splits.result()), since.result(), till.result()}};
    }
};


} // namespace dtos
} // namespace api
} // namespace components
} // namespace splitio

#endif
