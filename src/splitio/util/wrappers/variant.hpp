#ifndef __SPLITIO_WRAPPERS_VARIANT_H
#define __SPLITIO_WRAPPERS_VARIANT_H

#include "splitio/util/config.hpp"

#ifdef USE_BOOST_PRIMITIVES
    #include "boost/variant.hpp"
#elif 201703L
    #include <variant>
#else
    #error You need either a compiler with C++17 support or boost
#endif

namespace splitio { 
namespace util { 
namespace wrappers {

#ifdef USE_BOOST_PRIMITIVES
    /**
     * @brief Alias to boost's variant implementation
     *
     * @tparam Args type that compose the variant
     */
    template<typename... Args>
    using variant = boost::variant<Args...>;

    template<typename TypeToFetch, typename... VariantTypes>
    constexpr TypeToFetch get(const boost::variant<VariantTypes...>& v) { return boost::get<TypeToFetch>(v); }
    template<typename TypeToFetch, typename... VariantTypes>
    constexpr TypeToFetch get(const boost::variant<VariantTypes...>&& v) { return boost::get<TypeToFetch>(v); }
    template<typename TypeToFetch, typename... VariantTypes>
    constexpr TypeToFetch get(boost::variant<VariantTypes...>& v) { return boost::get<TypeToFetch>(v); }
    template<typename TypeToFetch, typename... VariantTypes>
    constexpr TypeToFetch get(boost::variant<VariantTypes...>&& v) { return boost::get<TypeToFetch>(v); }


    template<typename TypeHeld, typename... VariantTypes>
    constexpr bool holds_alternative(const boost::variant<VariantTypes...>& v) { return boost::get<TypeHeld>(&v) != nullptr; }
    template<typename TypeHeld, typename... VariantTypes>
    constexpr bool holds_alternative(const boost::variant<VariantTypes...>&& v) { return boost::get<TypeHeld>(&v) != nullptr; }
    template<typename TypeHeld, typename... VariantTypes>
    constexpr bool holds_alternative(boost::variant<VariantTypes...>& v) { return boost::get<TypeHeld>(&v) != nullptr; }
    template<typename TypeHeld, typename... VariantTypes>
    constexpr bool holds_alternative(boost::variant<VariantTypes...>&& v) { return boost::get<TypeHeld>(&v) != nullptr; }


#elif 201703L
    /**
     * @brief C++17 STL implementation of variant
     *
     * @tparam Args type that compose the variant
     */
    template<typename... Args>
    using variant = std::variant<Args...>;

    /**
     * @brief 
     *
     * @tparam  TypeToFetch type we want to retrieve from the variant
     * @tparam  VariantTypes types that form the variant being queried
     * @param   v variant to be queried
     *
     * @return data requested (if the type is valid)
     */
    template<typename TypeToFetch, typename... VariantTypes>
    constexpr TypeToFetch get(const std::variant<VariantTypes...>& v) { return std::get<TypeToFetch>(v); }
    template<typename TypeToFetch, typename... VariantTypes>
    constexpr TypeToFetch get(const std::variant<VariantTypes...>&& v) { return std::get<TypeToFetch>(v); }
    template<typename TypeToFetch, typename... VariantTypes>
    constexpr TypeToFetch get(std::variant<VariantTypes...>& v) { return std::get<TypeToFetch>(v); }
    template<typename TypeToFetch, typename... VariantTypes>
    constexpr TypeToFetch get(std::variant<VariantTypes...>&& v) { return std::get<TypeToFetch>(v); }

    /**
     * @brief whether the holder keeps data of type TypeHeld
     *
     * @tparam TypeHeld     type we're interested in
     * @tparam VariantTypes types that form the variant whose current type is being queried
     * @param v             variant whose type is being queried
     *
     * @return true if the data in holder is of type TypeHeld
     */
    template<typename TypeHeld, typename... VariantTypes>
    constexpr bool holds_alternative(const std::variant<VariantTypes...>& v) { return std::holds_alternative<TypeHeld>(v); }
    template<typename TypeHeld, typename... VariantTypes>
    constexpr bool holds_alternative(const std::variant<VariantTypes...>&& v) { return std::holds_alternative<TypeHeld>(v); }
    template<typename TypeHeld, typename... VariantTypes>
    constexpr bool holds_alternative(std::variant<VariantTypes...>& v) { return std::holds_alternative<TypeHeld>(v); }
    template<typename TypeHeld, typename... VariantTypes>
    constexpr bool holds_alternative(std::variant<VariantTypes...>&& v) { return std::holds_alternative<TypeHeld>(v); }

#endif

} // namespace wrappers
} // namespace util
} // namespace splitio

#endif // __SPLITIO_WRAPPERS_VARIANT_H
