#ifndef SPLITIO_COMPONENTS_API_FETCHER_COMMON_FETCHER_HPP
#define SPLITIO_COMPONENTS_API_FETCHER_COMMON_FETCHER_HPP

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
