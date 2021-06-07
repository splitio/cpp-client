#ifndef SPLITIO_FOUNDATION_COREUTIL_ANY_ITERATOR_HPP
#define SPLITIO_FOUNDATION_COREUTIL_ANY_ITERATOR_HPP

// Adapted from https://github.com/TinyTinni/AnyIterator/blob/master/any_iterator.hpp
#include <array>
#include <cassert>
#include <iterator>
#include <cstdlib>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace splitio {
namespace foundation {
namespace coreutil {

namespace detail {

template<int64_t Capacity = 1>
class IteratorStorage
{
    static_assert(Capacity > 0, "storage size must be of at least one WORD");
 
    public:

    IteratorStorage() = default;
    ~IteratorStorage() { clear(); }
    IteratorStorage(const IteratorStorage&) = delete;
    IteratorStorage(IteratorStorage&&) noexcept = default;
    IteratorStorage& operator=(const IteratorStorage&) = delete;
    IteratorStorage& operator=(IteratorStorage&&) noexcept;

    constexpr static const int64_t BufferCapacity = Capacity;
    constexpr static const int64_t BufferCapacityInBytes = BufferCapacity * sizeof(void*);

    const void* address() const { return (is_local()) ? &data_[0] : data_[0]; }
    void* address() { return (is_local()) ? &data_[0] : data_[0]; }
    bool is_local() const { return (status_ & StatusNonlocal) == 0; }
    size_t size() const { return size_; }

    void setup(size_t size)
    {
        data_.fill(0);
        size_ = size;

        if (size <= BufferCapacityInBytes) return;

        data_[0] = std::malloc(size_);
        if (data_[0] == nullptr) {
#ifndef SPLITIO_CONFIG_DISABLE_EXCEPTIONS
            throw std::bad_alloc();
#else
            std::terminate();
#endif
        }
        status_ |= StatusNonlocal;
    }

    void clear()
    {
        if (is_local()) return;

        // wipe-out heap allocated memory
        if (data_[0] == nullptr) return;
        std::free(data_[0]);
    }

    private:
    constexpr static const int64_t StatusNonlocal = (1 << 0);

    std::array<void*, BufferCapacity> data_;
    size_t size_{0};
    int64_t status_{0};
};

template<typename T>
struct TypeErasedIteratorVtable
{
    public:

    template<typename Iterator>
    explicit TypeErasedIteratorVtable(const Iterator&) :
        inc_fn_{&inc<Iterator>},
        equal_fn_{&equal<Iterator>},
        const_deref_fn_{&const_deref<Iterator>},
        deref_fn_{&deref<Iterator>},
        dtor_fn_{&destructor<Iterator>},
        copy_ctor_fn_{copy_constructor<Iterator>},
        move_ctor_fn_{move_constructor<Iterator>}
    {}

    ~TypeErasedIteratorVtable() = default;
    TypeErasedIteratorVtable(const TypeErasedIteratorVtable&) = default;
    TypeErasedIteratorVtable(TypeErasedIteratorVtable&&) noexcept = default;
    TypeErasedIteratorVtable& operator=(const TypeErasedIteratorVtable&) = default;
    TypeErasedIteratorVtable& operator=(TypeErasedIteratorVtable&&) noexcept = default;

    void increment(void* it)                                { inc_fn_(it); }
    bool equal_to(const void* lhs, const void* rhs) const   { return equal_fn_(lhs, rhs); }
    const T* const_dereference(const void* it) const        { return const_deref_fn_(it); }
    T* dereference(void* it)                                { return deref_fn_(it); }
    void destruct(void* it)                                 { dtor_fn_(it); }
    void copy_construct(void* where, const void* it)        { copy_ctor_fn_(where, it); }
    void move_construct(void* where, const void* it)        { move_ctor_fn_(where, it); }

    // used to compare 2 different vtables for equality.
    // Since each object is stored in static memory space, not bound to the instance,
    // different addresses mean different types.
    const void * static_address() const { return reinterpret_cast<void*>(inc_fn_); }

    private:

    // function pointers to template-instantiated iterator-specific functions
    void        (*inc_fn_)(void*);
    bool        (*equal_fn_)(const void*, const void*);
    const T*    (*const_deref_fn_)(const void*);
    T*          (*deref_fn_)(void*);
    void        (*dtor_fn_)(void*);
    void        (*copy_ctor_fn_)(void*, const void*);
    void        (*move_ctor_fn_)(void*, const void*);

    template<typename Iterator>
    static void inc(void* ptr)
    {
        ++(*reinterpret_cast<Iterator*>(ptr));
    }

    template<typename Iterator>
    static const T* const_deref(const void* ptr)
    {
        // one * to convert the pointer to the iterator
        // another * to get a reference to the element held by the iterator
        // a & to get the address of the actual element.
        return &(*(*reinterpret_cast<const Iterator*>(ptr)));
    }

    template<typename Iterator>
    static T* deref(void* ptr)
    {
        // one * to convert the pointer to the iterator
        // another * to get a reference to the element held by the iterator
        // a & to get the address of the actual element.
        return &(*(*reinterpret_cast<Iterator*>(ptr)));
    }

    template<typename Iterator>
    static bool equal(const void* lhs, const void* rhs)
    {
        return *reinterpret_cast<const Iterator*>(lhs) == *reinterpret_cast<const Iterator*>(rhs);
    }

    template<typename Iterator>
    static void destructor(void* ptr)
    {
        reinterpret_cast<Iterator*>(ptr)->~Iterator();
    }

    template<typename Iterator>
    static void copy_constructor(void* dst, const void* src)
    {
        auto as_iter{reinterpret_cast<const Iterator*>(src)};
        new (dst) Iterator(*as_iter);
    }

    template<typename Iterator>
    static void move_constructor(void* dst, const void* src)
    {
        new (dst) Iterator(std::move(*reinterpret_cast<const Iterator*>(src)));
    }
};

} // namespace detail

template<typename T>
class AnyForwardIterator : public std::iterator<std::forward_iterator_tag, T>
{
    public:

    template <typename Iterator>
    AnyForwardIterator(const Iterator& iter) : // NOLINT(google-explicit-constructor)
        vtable_{vtable_t{iter}}
    {
        storage_.setup(sizeof(Iterator));
        vtable_.copy_construct(storage_.address(), reinterpret_cast<const void*>(&iter));
    }

    template<typename Iterator, typename = typename std::enable_if<std::is_rvalue_reference<Iterator>::value>::type>
    explicit AnyForwardIterator(Iterator&& iter) :
        vtable_{vtable_t{iter}}
    {
        storage_.setup(sizeof(Iterator));
        vtable_.move_construct(storage_.address(), reinterpret_cast<const void*>(&iter));
    }

    AnyForwardIterator(const AnyForwardIterator& iter) :
        vtable_(iter.vtable_)
    {
        storage_.setup(iter.storage_.size());
        vtable_.copy_construct(storage_.address(), iter.storage_.address());
    }

    AnyForwardIterator(AnyForwardIterator&& iter) noexcept :
        vtable_(std::move(iter.vtable_))
    {
        storage_.setup(iter.storage_.size());
        vtable_.move_construct(storage_.address(), iter.storage_.address());
    }

    template <typename Iterator>
    AnyForwardIterator& operator=(const Iterator& iter)
    {
        vtable_.destruct(storage_.address());
        storage_.clear();
        vtable_ = vtable_t{iter};
        vtable_.copy_construct(storage_.address(), reinterpret_cast<const void*>(&iter));
        return *this;
    }

    template <typename Iterator, class = typename std::enable_if<std::is_rvalue_reference<Iterator>::value>::type>
    AnyForwardIterator& operator=(Iterator&& iter)
    {
        vtable_.destruct(storage_.address());
        storage_.clear();
        vtable_ = vtable_t{iter};
        vtable_.move_construct(storage_.address(), reinterpret_cast<const void*>(&iter));
        return *this;
    }

    AnyForwardIterator& operator=(const AnyForwardIterator& iter)
    {
        if (this == &iter) return *this;

        vtable_.destruct(storage_.address());
        storage_.clear();

        vtable_ = iter.vtable_;

        storage_.setup(iter.storage_.size());
        vtable_.copy_construct(storage_.address(), iter.storage_.address());
        return *this;
    }

    AnyForwardIterator& operator=(AnyForwardIterator&& iter) noexcept
    {
        if (this == &iter) return *this;

        vtable_.destruct(storage_.address());
        storage_.clear();

        vtable_ = iter.vtable_;

        storage_.setup(iter.storage_.size());
        vtable_.move_construct(storage_.address(), iter.storage_.address());
        return *this;
    }

    ~AnyForwardIterator() 
    {
        vtable_.destruct(storage_.address());
    }

    bool operator==(const AnyForwardIterator& _rhs) const
    {
        if (vtable_.static_address() != _rhs.vtable_.static_address()) //different types
            return false;
        return vtable_.equal_to(storage_.address(), _rhs.storage_.address());
    }

    template <typename Iterator>
    bool operator==(const Iterator& _rhs) const
    {
        return vtable_.equal_to(storage_.address(), reinterpret_cast<const void*>(&_rhs));
    }

    template <typename Iterator>
    bool operator!=(const Iterator& _rhs) const
    {
        return !operator==(_rhs);
    }

    /// Standard pre-increment operator
    AnyForwardIterator& operator++()
    {
        vtable_.increment(storage_.address());
        return *this;
    }

    /// Standard post-increment operator
    AnyForwardIterator operator++(int)
    {
        AnyForwardIterator cpy(*this);
        vtable_.increment(storage_.address());
        return cpy;
    }

    T& operator*()
    {
        return *(vtable_.dereference(storage_.address()));
    }

    T* operator->()
    {
        return vtable_.dereference(storage_.address());
    }

    const T& operator*() const
    {
        return *(vtable_.const_dereference(storage_.address()));
    }

    const T* operator->() const
    {
        return vtable_.const_dereference(storage_.address());
    }

    private:
    using vtable_t = detail::TypeErasedIteratorVtable<T>;

    detail::IteratorStorage<1> storage_;
    vtable_t vtable_;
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
