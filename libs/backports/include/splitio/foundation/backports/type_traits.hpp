#ifndef SPLITIO_UTIL_TYPE_TRAITS_HPP
#define SPLITIO_UTIL_TYPE_TRAITS_HPP

namespace splitio {
namespace foundation {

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

} // namespace foundation
} // namespace splitio

#endif // SPLITIO_UTIL_TYPE_TRAITS_HPP
