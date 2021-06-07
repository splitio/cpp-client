#ifndef SPLITIO_FOUNDATION_COREUTIL_ANY_ITERATOR_HPP
#define SPLITIO_FOUNDATION_COREUTIL_ANY_ITERATOR_HPP

// Adapted from https://github.com/TinyTinni/AnyIterator/blob/master/any_iterator.hpp

#include <cassert>
#include <iterator>

#include <cstdlib> //malloc, realloc
#include <type_traits>
#include <utility>

namespace splitio {
namespace foundation {
namespace coreutil {

template<typename T>
class AnyForwardIterator : public std::iterator<std::forward_iterator_tag, T>
{
    struct VTable
    {
        void        (*const inc_fn)(void*);
        bool        (*const equal_fn)(const void*, const void*);
        const T*    (*const deref_fn)(const void*);
        void        (*const dtor_fn)(void*);
        void        (*const copy_ctor_fn)(void**, const void*);
        void        (*const move_ctor_fn)(void**, const void*);

        const size_t size;
    };

    template<typename IterType>
    VTable* get_vtable()
    {
        static VTable ti =
        {
            &AnyForwardIterator::inc<IterType>,
            &AnyForwardIterator::equal<IterType>,
            &AnyForwardIterator::deref<IterType>,
            &AnyForwardIterator::dtor<IterType>,
            &AnyForwardIterator::copyConstructor<IterType>,
            &AnyForwardIterator::moveConstructor<IterType>,
            sizeof(IterType)
        };
        return &ti;
    }

    // used to destruct nothing e.g. used when the l-value should not destruct anything
    // Do not provide it to the user.
    struct NoDestruct
    {
        ~NoDestruct() = default; //only destructor is used
        NoDestruct(const NoDestruct&) { assert(false); }
        NoDestruct(NoDestruct&&) noexcept { assert(false); }
        NoDestruct operator++() { assert(false); return *this; }
        bool operator==(const NoDestruct&) const { assert(false); return false; }
        bool operator!=(const NoDestruct&) const { assert(false); return false; }
        //this function will never be called. just for compile correctness
        const T& operator*() const { assert(false); return *(reinterpret_cast<const T*>(this)); }
    };

    // small buffer optimization
    // when sizeof(Iter) <= sizeof(void*) aka type for the pointer
    // no malloc is done, everything is saved in the pointer itself
    // when the pointer is used as buffer, no deref is necessary
    // below are some helper functions.
    // Almost all logic is inside the iter_type-defined functions like inc etc.
    // which allows compile to have the buffer optimization without any overhead
    constexpr static bool is_small(size_t size)
    {
        return size <= sizeof(void*);
    }

    template<typename Iter>
    inline static constexpr void* get_voidp(void** _ptr)
    {
        return is_small(sizeof(Iter)) ? static_cast<void*>(_ptr) : *_ptr;
    }

    template<typename Iter>
    inline static constexpr const void* get_voidp(const void** _ptr)
    {
        return is_small(sizeof(Iter)) ? static_cast<const void*>(_ptr): *_ptr;
    }

    // wrapper functions for calling the memberfunction of the wrapped iterator
    template<typename Iter>
    static void inc(void* _ptr)
    {
        ++(*reinterpret_cast<Iter*>(_ptr));
    }

    template<typename Iter>
    static const T* deref(const void* _ptr)
    {
        // one * to convert the pointer to the iterator
        // another * to get a reference to the element held by the iterator
        // a & to get the address of the actual element.
        return &(*(*reinterpret_cast<const Iter*>(_ptr)));
    }

    template<typename Iter>
    static bool equal(const void* _lhs, const void* _rhs)
    {
        return *reinterpret_cast<const Iter*>(_lhs) == *reinterpret_cast<const Iter*>(_rhs);
    }

    template<typename Iter>
    static void dtor(void* _ptr)
    {
        reinterpret_cast<Iter*>(get_voidp<Iter>(&_ptr))->~Iter();
    }

    template<typename Iter>
    static void copyConstructor(void** _dst, const void* _src)
    {
        // dst = &storage_
        // _src
        auto small{is_small(sizeof(Iter))};
        auto as_iter{reinterpret_cast<const Iter*>(_src)};
        new (small ? _dst : *_dst) Iter(*as_iter);
    }

    template<typename Iter>
    static void moveConstructor(void** _dst, const void* _src)
    {
        new (is_small(sizeof(Iter)) ? _dst : *_dst) Iter(std::move(*reinterpret_cast<const Iter*>(_src)));
    }

    // helper functions
    inline void destruct()
    {
        vtable_->dtor_fn(storage_);
    }

    void update_vtable(const VTable* _newType)
    {
        destruct();
        if (vtable_->size < _newType->size) { // we need more space to hold the new iterator
            if (is_small(vtable_->size)) { // current iterator lives in stack, we might need to allocate heap
                alloc_if_needed(_newType->size);
            } else { // current iterator lives in heap, we need to realloc
                if (is_small(_newType->size)) { // not sure how this could happen
                    std::free(storage_);
                } else  {
                    storage_ = std::realloc(storage_, _newType->size);               
                }
            }
            assert_alloc(storage_,_newType->size);
        }
        vtable_ = _newType;
    }

    template<typename IterType>
    inline static constexpr const void* itertype_addr(const void** ptr)
    {
        return is_small(sizeof(IterType)) ? ptr : *ptr;
    }

    inline void copy_and_assign(const void* _src)
    {
        vtable_->copy_ctor_fn(&storage_, _src);
    }

    inline void move_iter(const void* _src)
    {
        vtable_->move_ctor_fn(&storage_, _src);
    }

    inline static void* alloc_if_needed(size_t size)
    {
        return (is_small(size)) ? nullptr : malloc(size);
    }

    inline static void assert_alloc(void* ptr, size_t size)
    {
        if (is_small(size) || ptr != nullptr) {
            return;
        }

#ifndef SPLITIO_CONFIG_DISABLE_EXCEPTIONS
        throw std::bad_alloc();
#else
        std::terminate();
#endif
    }

    // member variables
    void* storage_;
    const VTable* vtable_;

public:
    template <typename IterType, typename = typename std::enable_if<!std::is_rvalue_reference<IterType>::value>::type>
    explicit AnyForwardIterator(const IterType& iter) :
        storage_(alloc_if_needed(sizeof(IterType))),
        vtable_(get_vtable<IterType>())
    {
        assert_alloc(storage_, sizeof(IterType));
        copy_and_assign(reinterpret_cast<const void*>(&iter));
    }

    /*
    template<typename IterType, typename = typename std::enable_if<std::is_rvalue_reference<IterType>::value>::type>
    explicit AnyForwardIterator(IterType&& _iter) :
        storage_(alloc_if_needed(_iter.ti_->size)),
        vtable_(std::move(_iter.ti_))
    {
        assert_alloc(storage_,_iter.ti_->size);
        move_iter(_iter);
    }
    */

    AnyForwardIterator(const AnyForwardIterator& iter) :
        storage_(alloc_if_needed(iter.vtable_->size)),
        vtable_(iter.vtable_)
    {
        assert_alloc(storage_,iter.vtable_->size);
        copy_and_assign(&iter.storage_);
    }

    AnyForwardIterator(AnyForwardIterator&& iter) noexcept :
        storage_(iter.storage_),
        vtable_(iter.vtable_)
    {
        iter.vtable_ = get_vtable<NoDestruct>();
    }

    template <typename IterType, class = typename std::enable_if<!std::is_rvalue_reference<IterType>::value>::type >
    AnyForwardIterator& operator=(const IterType& iter)
    {
        update_vtable(get_vtable<IterType>());
        copy_and_assign(reinterpret_cast<const void*>(&iter));
        return *this;
    }

/*
    template <typename IterType, class = typename std::enable_if<std::is_rvalue_reference<IterType>::value>::type>
    AnyForwardIterator& operator=(IterType&& _iter)
    {
        switch_type(get_vtable<IterType>());
        const auto *ptr = reinterpret_cast<const void*>(&_iter);
        move_iter(itertype_addr<IterType>(&ptr));
        return *this;
    }
*/
    AnyForwardIterator& operator=(const AnyForwardIterator& iter)
    {
        if (this == &iter) {
            return *this;
        }
        update_vtable(iter.vtable_);
        copy_and_assign(&iter.storage_);
        return *this;
    }

    AnyForwardIterator& operator=(AnyForwardIterator&& iter) noexcept
    {
        std::swap(vtable_, iter.vtable_);
        std::swap(storage_, iter.storage_);
        //old ptr gets destructed via _iter
        return *this;
    }

    ~AnyForwardIterator() 
    {
        destruct();
        if (!is_small(vtable_->size))
            std::free(storage_);
    }

    bool operator==(const AnyForwardIterator& _rhs) const
    {
        if (vtable_ != _rhs.vtable_) //different types
            return false;
        return vtable_->equal_fn(&storage_, &_rhs.storage_);
    }

    template <typename IterType>
    bool operator==(const IterType& _rhs) const {
        return vtable_->equal_fn(&storage_, reinterpret_cast<const void*>(&_rhs));
    }

    template <typename IterType>
    bool operator!=(const IterType& _rhs) const{
        return !operator==(_rhs);
    }

    /// Standard pre-increment operator
    AnyForwardIterator& operator++() {
        vtable_->inc_fn(&storage_);
        return *this;
    }

    /// Standard post-increment operator
    AnyForwardIterator operator++(int) {
        AnyForwardIterator cpy(*this);
        vtable_->inc_fn(&storage_);
        return cpy;
    }

    const T& operator*() const {
        return *(vtable_->deref_fn(&storage_));
    }

    /// Standard pointer operator.
    const T* operator->() const {
        return vtable_->deref_fn(&storage_);
    }
};

} // namespace coreutil
} // namespace foundation
} // namespace splitio

template<typename IterT, typename T>
bool operator==(const IterT&& _lhs, const splitio::foundation::coreutil::AnyForwardIterator<T>&& _rhs)
{
    return _rhs.operator==(std::forward<IterT>(_lhs));
}

template<typename IterT, typename T>
bool operator!=(IterT&& _lhs, splitio::foundation::coreutil::AnyForwardIterator<T>&& _rhs)
{
    return _rhs.operator!=(std::forward<IterT>(_lhs));
}

#endif
