#ifndef SPLITIO_FOUNDATION_SERIALIZATION_COMMON_HPP
#define SPLITIO_FOUNDATION_SERIALIZATION_COMMON_HPP

#include <splitio/foundation/backports/memory.hpp>
#include <memory>
#include <type_traits>

namespace splitio {
namespace foundation {
namespace serialization {

namespace policies {

template<typename T>
class PolimorphicUniquePointer
{
    public:
    using return_t = std::unique_ptr<T>;

    template<typename Concrete, typename... Args>
    static return_t create(Args ...args)
    {
        static_assert(std::is_base_of<T, Concrete>::value, "the class supplied must be a base of the original");
        return foundation::backports::make_unique<Concrete>(std::forward<Args>(args)...);
    }
};

template<typename T>
class Value
{
    public:
    using return_t = T;

    template<typename... Args>
    static return_t create(Args ...args)
    {
        return T{std::forward<Args>(args)...};
    }
};

} // namespace policies

// Types that should be made available to serialization classes
template<typename Mapped, typename Serializer, template<typename> class CreationPolicy>
class SerializationTraits
{
    public:
    using mapped_t      = Mapped;
    using document_t    = typename Serializer::document_t;
    using reference_t   = typename Serializer::reference_t;
    using creator_t     = CreationPolicy<mapped_t>;
    using return_t      = typename creator_t::return_t;
    using result_t      = typename Serializer::template Result<return_t>;
    using sresult_t     = typename Serializer::template Result<document_t>;
    using no_result_t   = typename Serializer::NoResult;
    using error_t       = typename Serializer::Error;
};

// Helper macro to locally import type definitions into class without the need to use `typename` everywhere
#define ENABLE_SERIALIZATION_TRAITS(T, S, C)                                        \
    private:                                                                        \
    using traits_ = SerializationTraits<T, S, C>;   \
                                                                                    \
    public:                                                                         \
    using mapped_t      = typename traits_::mapped_t;                               \
    using document_t    = typename traits_::document_t;                             \
    using reference_t   = typename traits_::reference_t;                            \
    using creator_t     = typename traits_::creator_t;                              \
    using return_t      = typename traits_::return_t;                               \
    using result_t      = typename traits_::result_t;                               \
    using sresult_t     = typename traits_::sresult_t;                              \
    using no_result_t   = typename traits_::no_result_t;                            \
    using error_t       = typename traits_::error_t;                                \
                                                                                    \
    private:                                                                        \


} // namespace serialization
} // namespace foundation
} // namespace splitio

#endif
