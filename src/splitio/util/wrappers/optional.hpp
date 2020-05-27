#ifndef __SPLITIO_WRAPPERS_OPTIONAL_H
#define __SPLITIO_WRAPPERS_OPTIONAL_H

#ifdef USE_BOOST_PRIMITIVES
    #include "boost/optional.hpp"
#elif 201703L
    #include <optional>
#else
    #error You need either a compiler with C++17 support or boost
#endif

namespace splitio { 
namespace util { 
namespace wrappers {

#ifdef USE_BOOST_PRIMITIVES
    /**
     * @brief Optional implementation from Boost
     *
     * @tparam Args type optionally held.
     */
    template<typename... Args>
    using optional = boost::optional<Args...>;

    /**
     * @brief Constant indicating an empty optional in boost
     */
    const auto nullopt = boost::none; // NOLINT(readability-identifier-naming)
#elif 201703L
    /**
     * @brief C++17 STL implementation of optional
     *
     * @tparam Args type optionaly held.
     */
    template<typename... Args>
    using optional = std::optional<Args...>;

    /**
     * @brief Constant indicating an empty optional in STL
     */
    const auto nullopt = std::nullopt; // NOLINT(readability-identifier-naming)
#endif


} // namespace wrappers
} // namespace util
} // namespace splitio

#endif // __SPLITIO_WRAPPERS_OPTIONAL_H
