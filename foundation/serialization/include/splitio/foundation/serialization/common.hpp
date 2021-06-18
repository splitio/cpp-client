#ifndef SPLITIO_FOUNDATION_SERIALIZATION_COMMON_HPP
#define SPLITIO_FOUNDATION_SERIALIZATION_COMMON_HPP

#include <splitio/foundation/backports/memory.hpp>
#include <memory>
#include <type_traits>

namespace splitio {
namespace foundation {
namespace serialization {

namespace policies {

/// \brief  Policy that creates deserialized objects as unique pointers
///
/// Unique pointers can have a superclass-type even when the stored object
/// is a child.
///
/// \tparam Type of created Object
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

/// \brief  Policy that creates deserialized objects in the stack (value semantics)
///
/// \tparam Type of created Object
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

/// \brief  Traits class that provides several type alias to be used in mappers
///
/// This class is mean to be used with the SPLITIO_ENABLE_SERIALIZATION_TRAITS macro
///
/// \tparam Mapped          Type of object being mapped
/// \tparam Serializer      Serialization framework being used
/// \tparam CreationPolicy  How/Where to create deserialized objects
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
    using iterator_t    = typename Serializer::iterator_t;
};

} // namespace serialization
} // namespace foundation
} // namespace splitio

/// \brief  Macro with type definitions meant for  Mapper classes
///
/// This macro should be used early in the Mapper class definition. 
/// It will provide the class with several type definitions, including iterators,
/// errors, result types, etc, to reduce the verbosity of mappers
///
/// \param T    Object being mapped
/// \param S    Serialization framework
/// \param C    Creation policy
#define SPLITIO_ENABLE_SERIALIZATION_TRAITS(T, S, C)                                    \
    private:                                                                            \
    using traits_ = splitio::foundation::serialization::SerializationTraits<T, S, C>;   \
                                                                                        \
    public:                                                                             \
    using mapped_t      = typename traits_::mapped_t;                                   \
    using document_t    = typename traits_::document_t;                                 \
    using reference_t   = typename traits_::reference_t;                                \
    using creator_t     = typename traits_::creator_t;                                  \
    using return_t      = typename traits_::return_t;                                   \
    using result_t      = typename traits_::result_t;                                   \
    using sresult_t     = typename traits_::sresult_t;                                  \
    using no_result_t   = typename traits_::no_result_t;                                \
    using error_t       = typename traits_::error_t;                                    \
    using iterator_t    = typename traits_::iterator_t;                                 \
                                                                                        \
    private:                                                                            \

#endif
