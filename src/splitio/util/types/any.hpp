#ifndef SPLITIO_UTIL_ANY
#define SPLITIO_UTIL_ANY

#include <type_traits>

class any
{

    private:
        template<typename T>
        struct requires_allocation :
        std::integral_constant<bool,
            !(std::is_nothrow_move_constructible<T>::value      // N4562 §6.3/3 [any.class]
            && sizeof(T) <= sizeof(storage_union::stack)
            && std::alignment_of<T>::value <= std::alignment_of<storage_union::stack_storage_t>::value)>
        {};


#endif // SPLITIO_UTIL_ANY
