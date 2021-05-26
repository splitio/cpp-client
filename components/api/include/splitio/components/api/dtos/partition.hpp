#ifndef SPLITIO_COMPONENTS_API_DTOS_PARTITION_HPP
#define SPLITIO_COMPONENTS_API_DTOS_PARTITION_HPP

#include <splitio/foundation/coreutil/expected.hpp>
#include <splitio/components/models/partition.hpp>

namespace splitio {
namespace components {
namespace api {
namespace dtos {

using splitio::components::models::Partition;
template<typename Serializer, template<typename> class CreationPolicy>
class PartitionMapper
{
    public:
    using mapped_t      = Partition;
    using creator_t     = CreationPolicy<mapped_t>;
    using return_t      = typename creator_t::return_t;
    using document_t    = typename Serializer::document_t;
    using result_t      = typename Serializer::template Result<return_t>;
    using no_result_t   = typename Serializer::NoResult;
    using error_t       = typename Serializer::Error;

    static result_t from_document(document_t document)
    {
        auto e_treatment{document.get_string("treatment")};
        auto e_size{document.get_int("size")};

        if (e_treatment.has_result() && e_size.has_result()) {
            return result_t{creator_t::create(std::move(e_treatment.result()), e_size.result())};
        }

        return no_result_t{error_t::DeserializationError};
    }
};

} // namespace dtos
} // namespace api
} // namespace components
} // namespace splitio

#endif
