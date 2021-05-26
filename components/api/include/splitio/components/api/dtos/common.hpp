#ifndef SPLITIO_COMPONENTS_API_DTOS_COMMON_HPP
#define SPLITIO_COMPONENTS_API_DTOS_COMMON_HPP

#include <splitio/foundation/backports/memory.hpp>
#include <memory>
#include <type_traits>

namespace splitio {
namespace components {
namespace api {
namespace dtos {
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
} // namespace dtos
} // namespace api
} // namespace components
} // namespace splitio

#endif
