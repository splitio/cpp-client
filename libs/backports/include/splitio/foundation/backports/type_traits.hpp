#ifndef SPLITIO_UTIL_TYPE_TRAITS_HPP
#define SPLITIO_UTIL_TYPE_TRAITS_HPP

#include <type_traits>
#include <functional>

namespace splitio {
namespace foundation {
namespace backports {

/// \brief Calculate the max of 2 numbers at compile time
///
/// \tparam T Type of elements being compared
/// \param t  First element
/// \param u  Second element
///
/// \return   The greatest number
template<typename T> 
constexpr T constexpr_max(T t, T u) {
    return t > u ? t : u;
}

template <typename F, typename... Args>
struct is_invocable : // NOLINT
    std::is_constructible<
        std::function<void(Args ...)>,
        std::reference_wrapper<typename std::remove_reference<F>::type>
    >
{};

template <typename R, typename F, typename... Args>
struct is_invocable_r : // NOLINT
    std::is_constructible<
        std::function<R(Args ...)>,
        std::reference_wrapper<typename std::remove_reference<F>::type>
    >
{};

} // namespace backports
} // namespace foundation
} // namespace splitio

#endif // SPLITIO_UTIL_TYPE_TRAITS_HPP
