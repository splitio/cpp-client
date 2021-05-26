#ifndef SPLITIO_UTIL_BACKPORTS_HPP
#define SPLITIO_UTIL_BACKPORTS_HPP

#include <array>
#include <cstddef>
#include <type_traits>
#include <initializer_list>

namespace splitio {
namespace foundation {
namespace backports {

/// \brief Returns the size of a container object
///
/// \tparam C Container type
/// \param c  Container value
///
/// \return size of the container
template <typename C>
constexpr auto size(const C& c) -> decltype(c.size())
{
    return c.size();
}

/// \brief Returns the size of a container object
///
/// \tparam C Container type
/// \param c  Container value
///
/// \return size of the container
template <typename C>
constexpr auto size(C& c) -> decltype(c.size())
{
    return c.size();
}

/// \copydoc auto size(const C& c)
template <typename T, std::size_t N>
constexpr std::size_t size(const T (&)[N]) noexcept // NOLINT(modernize-avoid-c-arrays) -- not using raw arrays, just being compatible with them
{
    return N;
}

/// \brief Returns a pointer to the raw data of a container
///
/// \tparam C Container type
/// \param c.data(
///
/// \return a pointer to the raw data
template <typename C>
constexpr auto data(C& c) -> decltype(c.data())
{
    return c.data();
}

/// \copydoc auto data(C& c)
template <typename C>
constexpr auto data(const C& c) -> decltype(c.data())
{
    return c.data();
}

/// \copydoc auto data(C& c)
template <typename T, std::size_t N>
constexpr T* data(T (&array)[N]) noexcept // NOLINT(modernize-avoid-c-arrays) -- not using raw arrays, just being compatible with them
{
    return array;
}

/// \copydoc auto data(C& c)
template <typename E>
constexpr const E* data(std::initializer_list<E> il) noexcept
{
    return il.begin();
}

/// \brief Utility metafunction that maps a sequence of any types to the type void
template <typename...>
using void_t = void;

/// \brief Remove const, volatile and reference qualifiers off a type
///
/// \tparam T Type to strip off cv & ref qualifiers from
template <typename T>
using uncvref_t = typename std::remove_cv<typename std::remove_reference<T>::type>::type;

} // namespace backports 
} // namespace foundation
} // namespace splitio

#endif
