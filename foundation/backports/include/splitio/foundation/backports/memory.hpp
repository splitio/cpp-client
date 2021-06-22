#ifndef SPLITIO_FOUNDATION_BACKPORTS_MEMORY_HPP
#define SPLITIO_FOUNDATION_BACKPORTS_MEMORY_HPP

#include <memory>

namespace splitio {
namespace foundation {
namespace backports {

/// \brief Create a unique-pointer from constructor arguments for a specific type
///
/// \tparam T       Type of the object that will be constructed in heap 
/// \tparam Args    Type of the arguments that will be forwarded to T's constructor
/// \param  args    Arguments to forward to T's constructor    
template<typename T, typename ...Args>
std::unique_ptr<T> make_unique(Args... args) {
    return std::unique_ptr<T>{new T{std::forward<Args>(args)...}};
}

} // namespace backports
} // namespace foundation
} // namespace splitio


#endif
