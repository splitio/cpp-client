#ifndef __SPLITIO_UTIL_RESULT_HPP
#define __SPLITIO_UTIL_RESULT_HPP

#include "splitio/util/config.hpp"
#include "splitio/util/backports/helpers.hpp"
#include <type_traits>

namespace splitio {
namespace util {
inline namespace SPLITIO_NAMESPACE { // NOLINT(readability-identifier-naming)

namespace detail {

/// \brief  template meta-helpers to validate that ResultType & ErrorType can be used with the Result class
/// \{
template<class T, class = void>
struct HasOkErrorCode : std::false_type {};

template<class T>
struct HasOkErrorCode<T, typename backports::void_t<decltype(T::OK)>> : std::true_type {};

template<class T, class = void>
struct HasEmptyErrorCode : std::false_type {};

template<class T>
struct HasEmptyErrorCode<T, typename backports::void_t<decltype(T::EMPTY)>> : std::true_type {};
/// \}

} // namespace detail

/// \brief  Simple status/error codes
enum class SimpleErrorCode {EMPTY, OK, FAIL};

/// \brief  Class that may contain a ResultType object and an ErrorType object as well.
///
/// This class is meant to be used as return type for functions that may fail, allowing such functions
/// to return a special error code/information if needed, without using exceptions.
///
/// \tparam ResultType  type of the object held when the function returns correctly
/// \tparam ErrorType   error code signaling whether the result is valid or not as well as some extra info if desired.
template<typename ResultType, typename ErrorType = SimpleErrorCode>
class Result
{
    static_assert(detail::HasEmptyErrorCode<ErrorType>::value, "ErrorType needs to have a ::EMPTY member");
    static_assert(detail::HasOkErrorCode<ErrorType>::value, "ErrorType needs to have a ::OK member");
    static_assert(!std::is_same<ResultType, ErrorType>::value, "ResultType and Errortype MUST be different");
    static_assert(std::is_default_constructible<ResultType>::value, "ResultType must be default-constructible");

    public:
    using error_t = ErrorType;

    /// \brief  Implicit conversion (constructor) of a successful result from an l-value
    ///
    /// \note   Error gets automatically set to OK
    ///
    /// \param  result  successful result object
    Result(const ResultType& result) : result_(result), error_(ErrorType(ErrorType::OK)) {}       // NOLINT(google-explicit-constructor,modernize-pass-by-value)

    /// \brief  Implicit conversion (constructor) of a succesful result from an r-value
    ///
    /// \note   Error gets automatically set to OK
    ///
    /// \param  result  successful result object
    Result(ResultType&& result) : result_(std::move(result)), error_(ErrorType(ErrorType::OK)) {} // NOLINT(google-explicit-constructor)

    /// \brief  Implicit conversion (constructor) of a failed result from an error
    ///
    /// \note   Result gets default initialized
    ///
    /// \param  result  result object with error code
    Result(const ErrorType& error) : error_(error) {}                                             // NOLINT(google-explicit-constructor)

    /// \brief  Default constructor. Sets error/satus to ::EMPTY
    Result() : error_(ErrorType::EMPTY) {}

    /// \brief  Default implementation of special members
    /// \{
    Result(const Result&) = default;
    Result(Result&&) noexcept = default;
    Result& operator=(const Result&) = default;
    Result& operator=(Result&&) noexcept = default;
    ~Result() = default;
    /// \}

    /// \brief  Access to result object via const-reference
    ///
    /// \return const-reference to result onbject
    const ResultType& get() const { return result_; }

    /// \brief  Access to the error object via const reference
    ///
    /// \return const-reference to the error held
    const ErrorType& error() const { return error_; }

    /// \brief  Whether the result is valid or not
    ///
    /// \return true if error == OK
    bool ok() const { return error_ == ErrorType::OK; }

    private:
    ResultType result_;
    ErrorType error_;
};

} // namespace SPLITIO_NAMESPACE
} // namespace util
} // namespace splitio

#endif // __SPLITIO_UTIL_RESULT_HPP
