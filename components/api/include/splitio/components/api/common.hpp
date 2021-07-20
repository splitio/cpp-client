#ifndef SPLITIO_COMPONENTS_API_FETCHER_COMMON_FETCHER_HPP
#define SPLITIO_COMPONENTS_API_FETCHER_COMMON_FETCHER_HPP

#include <utility> // for int64_t

namespace splitio {
namespace components {
namespace api {
namespace detail {

/// \brief  Struct representing an API error that can be mapped to more than one category
/// TODO(mredolatti): Consider using std::error_code & std::error_category
struct ApiError
{
    /// \brief  Error types/categories
    enum class Type
    {
        Transport,
        HttpStatus,
        Parsing
    };

    /// \brief   type erasing constructor
    ///
    /// \tparam  IntegerErrorCode   Original enum/category
    /// \param   t                  Type/category
    /// \param   c                  Code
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
