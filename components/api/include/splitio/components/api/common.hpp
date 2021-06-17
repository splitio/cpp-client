#ifndef SPLITIO_COMPONENTS_API_FETCHER_COMMON_FETCHER_HPP
#define SPLITIO_COMPONENTS_API_FETCHER_COMMON_FETCHER_HPP

#include <splitio/foundation/coreutil/expected.hpp>
#include <splitio/foundation/logging/logging.hpp>
#include <splitio/foundation/serialization/json.hpp>
#include <splitio/foundation/serialization/common.hpp>
#include <splitio/foundation/http/request.hpp>
#include <splitio/foundation/http/response.hpp>
#include <splitio/components/api/client.hpp>
#include <splitio/components/api/dtos/split_changes.hpp>

#include <string>
#include <utility>

namespace splitio {
namespace components {
namespace api {
namespace detail {

struct ApiError
{
    enum class Type
    {
        Transport,
        HttpStatus,
        Parsing
    };

    template<typename IntegerErrorCode>
    ApiError(Type t, IntegerErrorCode c) :
        type{t},
        code{static_cast<int64_t>(c)}
    {}

    const Type type;
    const int64_t code;
};

} // namespace detail
} // namespace api
} // namespace components
} // namespace splitio

#endif
