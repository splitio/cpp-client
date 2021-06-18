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

/// \brief Holds a concrete iterator of up to `Capacity`
///
/// \tparam Capacity    Maximum allowed size for the stored iterator.
template<int64_t Capacity = 1>
class IteratorStorage
{
    static_assert(Capacity > 0, "storage size must be of at least one WORD");
 
    public:

    /// \name Default special functions`
    /// \{
    IteratorStorage() = default;
    ~IteratorStorage() { clear(); }
    IteratorStorage(const IteratorStorage&) = delete;
    IteratorStorage(IteratorStorage&&) noexcept = default;
    IteratorStorage& operator=(const IteratorStorage&) = delete;
    IteratorStorage& operator=(IteratorStorage&&) noexcept;
    /// \}

    constexpr static const int64_t BufferCapacity = Capacity;
    constexpr static const int64_t BufferCapacityInBytes = BufferCapacity * sizeof(void*);

    /// \brief Gets the correct const address of the stored iterator, whether it's inheap or stack
    ///
    /// \return Memory address of the iterator
    const void* address() const
    {
        return (is_local()) ? &data_[0] : data_[0];
    }

    /// \brief Gets the correct address of the stored iterator, whether it's inheap or stack
    ///
    /// \return Memory address of the iterator
    void* address()
    {
        return (is_local()) ? &data_[0] : data_[0];
    }

    /// \brief Returns whether the iterator is stored locally (stack) or in the heap
    ///
    /// \return whether the iterator is stored in stack
    bool is_local() const
    {
        return (status_ & StatusNonlocal) == 0;
    }

    /// \brief Real size of the stored iterator
    ///
    /// \return size in bytes of the stored iterator
    size_t size() const
    {
        return size_;
    }

    /// \brief Sets up the storage to hold up to size bytes
    ///
    /// This will check if the current storage is able to hold the requested size.
    /// If it doesn't, it will allocate (more) memory on heap.
    ///
    /// \param Amount of bytes to hold.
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

    /// \brief Hand over previously requested memory if any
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

/// \brief  Vtable that forwards operations to the underlying concrete iterator
///
/// \tparam T   Type of element being iterator (underlying iterator's T)   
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

    /// \name special-functions
    /// \{
    ~TypeErasedIteratorVtable() = default;
    TypeErasedIteratorVtable(const TypeErasedIteratorVtable&) = default;
    TypeErasedIteratorVtable(TypeErasedIteratorVtable&&) noexcept = default;
    TypeErasedIteratorVtable& operator=(const TypeErasedIteratorVtable&) = default;
    TypeErasedIteratorVtable& operator=(TypeErasedIteratorVtable&&) noexcept = default;
    /// \}

    /// \name Iterator-Api
    ///
    /// These functions are exposed and used by the AnyIterator class
    /// to call (using the vtable) the original iterator's methods.
    /// 
    /// \{
    void increment(void* it)                                { inc_fn_(it); }
    bool equal_to(const void* lhs, const void* rhs) const   { return equal_fn_(lhs, rhs); }
    const T* const_dereference(const void* it) const        { return const_deref_fn_(it); }
    T* dereference(void* it)                                { return deref_fn_(it); }
    void destruct(void* it)                                 { dtor_fn_(it); }
    void copy_construct(void* where, const void* it)        { copy_ctor_fn_(where, it); }
    void move_construct(void* where, const void* it)        { move_ctor_fn_(where, it); }
    /// \}

    /// \brief Returns the address of the iterator's function inc. (which is static)
    ///
    /// used to compare 2 different vtables for equality.
    /// Since each object is stored in static memory space, not bound to the instance,
    /// different addresses mean different types.
    ///
    /// \return address to a static area of memory
    const void * static_address() const { return reinterpret_cast<void*>(inc_fn_); }

    private:

    /// \name Actual vtable implementation
    ///
    /// These function pointers are set to the underlying iterator class' methods.
    /// They point NOT to the iterator object, but to it's class functions.
    /// They are set each time we construct an iterator, or change it's type, and accessed
    /// every time we use an actual iterator's function.
    ///
    /// \{
    void        (*inc_fn_)(void*);
    bool        (*equal_fn_)(const void*, const void*);
    const T*    (*const_deref_fn_)(const void*);
    T*          (*deref_fn_)(void*);
    void        (*dtor_fn_)(void*);
    void        (*copy_ctor_fn_)(void*, const void*);
    void        (*move_ctor_fn_)(void*, const void*);
    /// \}

    /// \name raw-iterator wrapper functions generators
    ///
    /// These static function templates, are instantiated only ONCE PER TYPE and at compile time,
    /// whenever the vtable is instantiated for the first time in code for a particular iterator type.
    /// This allows us to take the address of these functions (which are type-safe) and use them in our vtable
    /// whenever we get instantantiated for a specific type.
    ///
    /// \{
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
    /// \}
};

} // namespace detail

/// \brief Generic class that can be constructed from any iterator with (at least) forward capabilites.
///
/// It uses type-erasure and a vtable to route requests to the correct methods, and supports both local
/// and non-local (heap) storage. Eventually, it should be extended for other iterator types.
///
/// \tparam T   Type of the element being iterated
template<typename T>
class AnyForwardIterator : public std::iterator<std::forward_iterator_tag, T>
{
    public:

    /// \brief Constructor template that accepts an iterator lvale and stores a copy
    ///
    /// \tparam Iterator    Type of the iterator supplied
    /// \param  iter        Iterator supplied
    template <typename Iterator>
    AnyForwardIterator(const Iterator& iter) : // NOLINT(google-explicit-constructor)
        vtable_{vtable_t{iter}}
    {
        storage_.setup(sizeof(Iterator));
        vtable_.copy_construct(storage_.address(), reinterpret_cast<const void*>(&iter));
    }

    /// \brief Constructor template that accepts an iterator rvalue, which is moved into this class
    ///
    /// note: function disabled if Iterator == AnyForwardIterator
    /// \tparam Iterator    Type of the iterator supplied
    /// \param  iter        Iterator supplied
    template<typename Iterator, typename = typename std::enable_if<std::is_rvalue_reference<Iterator>::value>::type>
    explicit AnyForwardIterator(Iterator&& iter) :
        vtable_{vtable_t{iter}}
    {
        storage_.setup(sizeof(Iterator));
        vtable_.move_construct(storage_.address(), reinterpret_cast<const void*>(&iter));
    }

    /// \brief Copy constructor
    ///
    /// Copies the vtable (just a bunch of pointers), sets up the storage so that the new iterator fits,
    /// and calls the underlying itearator's copy constructor (using the vtable)
    ///
    /// \param iter AnyForwardIterator lvalue ref
    AnyForwardIterator(const AnyForwardIterator& iter) :
        vtable_(iter.vtable_)
    {
        storage_.setup(iter.storage_.size());
        vtable_.copy_construct(storage_.address(), iter.storage_.address());
    }

    /// \brief Move constructor
    ///
    /// Moves the vtable (just a bunch of pointers), sets up the storage so that the new iterator fits,
    /// and calls the underlying itearator's move constructor (using the vtable)
    ///
    /// \param iter AnyForwardIterator rvalue ref
    AnyForwardIterator(AnyForwardIterator&& iter) noexcept :
        vtable_(std::move(iter.vtable_))
    {
        storage_.setup(iter.storage_.size());
        vtable_.move_construct(storage_.address(), iter.storage_.address());
    }

    /// \brief Template Copy assignment
    ///
    /// Used when assigning a concrete Iterator to *this
    /// Destroys current iterator and assign-creates a new one.
    /// It uses the current vtable, to destroy the current iterator, clears the storage (by freeing memory if necessary),
    /// copies the vtable (just a bunch of pointers), sets up the storage so that the new iterator fits,
    /// and calls the underlying itearator's copy constructor (using the vtable)
    ///
    /// \param iter Iterator lvalue ref
    template <typename Iterator>
    AnyForwardIterator& operator=(const Iterator& iter)
    {
        vtable_.destruct(storage_.address());
        storage_.clear();
        vtable_ = vtable_t{iter};
        vtable_.copy_construct(storage_.address(), reinterpret_cast<const void*>(&iter));
        return *this;
    }

    /// \brief Template move assignment
    ///
    /// Used when assigning a concrete Iterator to *this
    /// Destroys current iterator and assign-creates a new one.
    /// It uses the current vtable, to destroy the current iterator, clears the storage (by freeing memory if necessary),
    /// copies the vtable (just a bunch of pointers), sets up the storage so that the new iterator fits,
    /// and calls the underlying itearator's move constructor (using the vtable)
    ///
    /// \param iter Iterator rvalue ref
    template <typename Iterator, class = typename std::enable_if<std::is_rvalue_reference<Iterator>::value>::type>
    AnyForwardIterator& operator=(Iterator&& iter)
    {
        vtable_.destruct(storage_.address());
        storage_.clear();
        vtable_ = vtable_t{iter};
        vtable_.move_construct(storage_.address(), reinterpret_cast<const void*>(&iter));
        return *this;
    }

    /// \brief Regular Copy assignment
    ///
    /// Used when assigning a concrete Iterator to *this
    /// Destroys current iterator and assign-creates a new one.
    /// It uses the current vtable, to destroy the current iterator, clears the storage (by freeing memory if necessary),
    /// copies the vtable (just a bunch of pointers), sets up the storage so that the new iterator fits,
    /// and calls the underlying itearator's copy constructor (using the vtable)
    ///
    /// \param iter Iterator lvalue ref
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

    /// \brief Regular Move assignment
    ///
    /// Used when assigning a concrete Iterator to *this
    /// Destroys current iterator and assign-creates a new one.
    /// It uses the current vtable, to destroy the current iterator, clears the storage (by freeing memory if necessary),
    /// copies the vtable (just a bunch of pointers), sets up the storage so that the new iterator fits,
    /// and calls the underlying itearator's move constructor (using the vtable)
    ///
    /// \param iter Iterator rvalue ref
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

    /// \brief Destructor
    ///
    /// Uses the vtable to call the correct constructor.
    ~AnyForwardIterator() 
    {
        vtable_.destruct(storage_.address());
    }

    /// \brief Equality comparison
    ///
    /// \param _rhs const lvalue ref to another AnyForwardIterator
    ///
    /// \return true if they hold the same iterator type and their iterators are equal
    bool operator==(const AnyForwardIterator& _rhs) const
    {
        if (vtable_.static_address() != _rhs.vtable_.static_address()) //different types
            return false;
        return vtable_.equal_to(storage_.address(), _rhs.storage_.address());
    }

    /// \brief Compares this wrapper against a concrete iterator
    ///
    /// \param _rhs const lvalue ref to another AnyForwardIterator
    ///
    /// \return true if the supplied Iterator reference is equal to the one held by this class
    template <typename Iterator>
    bool operator==(const Iterator& _rhs) const
    {
        return vtable_.equal_to(storage_.address(), reinterpret_cast<const void*>(&_rhs));
    }

    /// \brief Compares this wrapper against a concrete iterator
    ///
    /// \param _rhs const lvalue ref to another AnyForwardIterator
    ///
    /// \return false if the supplied Iterator reference is equal to the one held by this class
    template <typename Iterator>
    bool operator!=(const Iterator& _rhs) const
    {
        return !operator==(_rhs);
    }

    /// \brief pre-Increment the underlying iterator
    ///
    /// \return a reference to this AnyForwardIterator
    AnyForwardIterator& operator++()
    {
        vtable_.increment(storage_.address());
        return *this;
    }

    /// \brief post-Increment the underlying iterator
    ///
    /// \return a reference to this AnyForwardIterator
    AnyForwardIterator operator++(int)
    {
        AnyForwardIterator cpy(*this);
        vtable_.increment(storage_.address());
        return cpy;
    }

    /// \brief Dereference the underlying iterator
    ///
    /// \return a reference to the element pointed by the underlying iterator
    T& operator*()
    {
        return *(vtable_.dereference(storage_.address()));
    }

    /// \brief Dereference (by pointer) the underlying iterator
    ///
    /// \return a pointer to the element pointed by the underlying iterator
    T* operator->()
    {
        return vtable_.dereference(storage_.address());
    }

    /// \brief const-Dereference the underlying iterator
    ///
    /// \return a reference to const of the element pointed by the underlying iterator
    const T& operator*() const
    {
        return *(vtable_.const_dereference(storage_.address()));
    }

    /// \brief Dereference (by pointer to const) the underlying iterator
    ///
    /// \return a pointer to const of the element pointed by the underlying iterator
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

/// \brief Compares a regular iterator to an AnyForwardIterator for equality
///
/// \tparam IterT   Regular iteartor type
/// \tparam T       Iterated type
/// \param _lhs     Regular iterator instance
/// \param _rhs     AnyIterator instance
///
/// \return true if the AnyForwardIterator holds an IterT and they're equal
template<typename IterT, typename T>
bool operator==(const IterT&& _lhs, const splitio::foundation::coreutil::AnyForwardIterator<T>&& _rhs)
{
    return _rhs.operator==(std::forward<IterT>(_lhs));
}

/// \brief Compares a regular iterator to an AnyForwardIterator for inequality
///
/// \tparam IterT   Regular iteartor type
/// \tparam T       Iterated type
/// \param _lhs     Regular iterator instance
/// \param _rhs     AnyIterator instance
///
/// \return false if the AnyForwardIterator holds an IterT and they're equal
template<typename IterT, typename T>
bool operator!=(IterT&& _lhs, splitio::foundation::coreutil::AnyForwardIterator<T>&& _rhs)
{
    return _rhs.operator!=(std::forward<IterT>(_lhs));
}

#endif
