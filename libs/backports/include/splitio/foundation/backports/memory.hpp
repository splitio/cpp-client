#ifndef SPLITIO_FOUNDATION_BACKPORTS_MEMORY_HPP
#define SPLITIO_FOUNDATION_BACKPORTS_MEMORY_HPP

#include <memory>

namespace splitio {
namespace foundation {
namespace backports {

template<typename T, typename ...Args>
std::unique_ptr<T> make_unique(Args... args) {
    return std::unique_ptr<T>{new T{std::forward<Args>(args)...}};
}

} // namespace backports
} // namespace foundation
} // namespace splitio


#endif
