#ifndef SPLITIO_UTIL_ANY_HPP
#define SPLITIO_UTIL_ANY_HPP

#include "type_traits.hpp"

#include <type_traits>
#include <vector>
#include <string>

namespace splitio {     // NOLINT(modernize-concat-nested-namespaces) -- C++11 doesn't support nested namespaces
namespace foundation {        // NOLINT(modernize-concat-nested-namespaces) -- C++11 doesn't support nested namespaces
namespace backports {   // NOLINT(modernize-concat-nested-namespaces) -- C++11 doesn't support nested namespaces

static constexpr int AnyLocalStorageSize = constexpr_max(sizeof(std::string), sizeof(std::vector<std::string>)); 
static constexpr int AnyLocalStorageAlignment = constexpr_max(alignof(std::string), alignof(std::vector<std::string>)); 

/// \brief  lite implementation of C++17's std::any
class any final // NOLINT(readability-identifier-naming) -- honouring original std name
{
public:

    /// \brief Empty constructor
    any() noexcept = default;

    /// \brief Copy constructor
    ///
    /// \param rhs rhs instance to copy from
    any(const any& rhs) : storage_helpers_(rhs.storage_helpers_)
    {
        if(!rhs.empty()) {
            rhs.storage_helpers_->copy(rhs.storage_, this->storage_);
        }
    }

    /// \brief Move constructor
    ///
    /// \param rhs instance to move from
    any(any&& rhs) noexcept : storage_helpers_(rhs.storage_helpers_)
    {
        if(!rhs.empty()) {
            rhs.storage_helpers_->move(rhs.storage_, this->storage_);
            rhs.storage_helpers_ = nullptr;
        }
    }

    /// \brief Simple destructor
    ~any()
    {
        this->clear();
    }

    /// \brief Main constructor template
    ///
    /// \tparam ValueType Type of the object being wrapped in an "any" instance
    /// \tparam typename type-based condition to prevent this template from matching against an "any" instance
    /// \param value Value to be wrapped
    template<typename ValueType, typename = typename std::enable_if<!std::is_same<typename std::decay<ValueType>::type, any>::value>::type>
    explicit any(ValueType&& value)
    {
        static_assert(std::is_copy_constructible<typename std::decay<ValueType>::type>::value, "T should be copy constructible");
        this->construct(std::forward<ValueType>(value));
    }

    /// \brief Assignment copy operator
    ///
    /// \param rhs object to copy from
    ///
    /// \return non-const reference to this `any` instance
    any& operator=(const any& rhs)
    {
        any(rhs).swap(*this);
        return *this;
    }

    /// \brief Assignment move operator
    ///
    /// \param rhs object to move from
    ///
    /// \return non-const reference this `any` instance
    any& operator=(any&& rhs) noexcept
    {
        any(std::move(rhs)).swap(*this);
        return *this;
    }

    /// \brief Replaces the currently wrapped object with the one being assigned from
    ///
    /// \tparam ValueType Type of the new value being wrapped
    /// \tparam typename type-based condition to prevent this template from matching an `any` instance
    /// \param value Value to wrap
    ///
    /// \return non-const reference to this `any` instance
    template<typename ValueType, typename = typename std::enable_if<!std::is_same<typename std::decay<ValueType>::type, any>::value>::type>
    any& operator=(ValueType&& value)
    {
        static_assert(std::is_copy_constructible<typename std::decay<ValueType>::type>::value, "T shall satisfy the CopyConstructible requirements.");
        any(std::forward<ValueType>(value)).swap(*this);
        return *this;
    }

    /// \brief Destroy current value (if any) and remove pointer to helper functions
    void clear() noexcept
    {
        if(!empty()) {
            this->storage_helpers_->destroy(storage_);
            this->storage_helpers_ = nullptr;
        }
    }

    /// \brief Returns whether a value is being held
    ///
    /// \return true if a value is being held
    bool empty() const noexcept
    {
        return this->storage_helpers_ == nullptr;
    }

    /// \brief Exchange the contents of this `any` instance with another one
    ///
    /// \param rhs `any` instance to exchange values with
    void swap(any& rhs) noexcept
    {
        if(this->storage_helpers_ != rhs.storage_helpers_) {
            any tmp(std::move(rhs));

            // The move operation executed above only affects storage & storage helpers,
            // which are overwritten below, not accessed. It's safe to ignore the warning
            rhs.storage_helpers_ = this->storage_helpers_; // NOLINT(bugprone-use-after-move)
            if(this->storage_helpers_ != nullptr) {
                this->storage_helpers_->move(this->storage_, rhs.storage_);
            }

            this->storage_helpers_ = tmp.storage_helpers_;
            if(tmp.storage_helpers_ != nullptr) {
                tmp.storage_helpers_->move(tmp.storage_, this->storage_);
                tmp.storage_helpers_ = nullptr;
            }
        } else { 
            if(this->storage_helpers_ != nullptr) this->storage_helpers_->swap(this->storage_, rhs.storage_);
        }
    }

    private:

    union storage_union
    {
        using local_storage_t = typename std::aligned_storage<AnyLocalStorageSize, AnyLocalStorageAlignment>::type;

        void*           nonlocal;
        local_storage_t local;      
    };

    struct storage_helpers_t // NOLINT(readability-identifier-naming) -- internal struct, keeping std naming format
    {
        /// \brief Destroys the value being held. Invalidates whathever data may remain!
        ///
        /// \param reference to the storage union to destroy
        void(*destroy)(storage_union&) noexcept;

        /// \brief copy the contents of one storage to another. If the storage is nonlocal, allocation will occur
        ///
        /// \param src  where to copy from
        /// \param dest where to copy to
        void(*copy)(const storage_union& src, storage_union& dest);

        /// \brief move the contents of one storage to another one. The state of the source is then undefined.
        ///
        /// \param src  where to move from
        /// \param dest where to move to
        void(*move)(storage_union& src, storage_union& dest) noexcept;

        /// \brief exchange the contents of 2 storages
        ///
        /// \param lhs storage to exchange contents with
        /// \param rhs storage to exchange contents with
        void(*swap)(storage_union& lhs, storage_union& rhs) noexcept;
    };

    /// \brief Storage helpers for types that DON'T fit in `any`'s predefined storage (require extra heap allocation)
    ///
    /// \tparam T type of the value held in storage
    template<typename T>
    struct nonlocal_storage_helpers // NOLINT(readability-identifier-naming) -- internal struct, keeping std naming format
    {
        static void destroy(storage_union& storage) noexcept
        {
            delete reinterpret_cast<T*>(storage.nonlocal);
        }

        static void copy(const storage_union& src, storage_union& dest)
        {
            dest.nonlocal = new T(*reinterpret_cast<const T*>(src.nonlocal));
        }

        static void move(storage_union& src, storage_union& dest) noexcept
        {
            dest.nonlocal = src.nonlocal;
            src.nonlocal = nullptr;
        }

        static void swap(storage_union& lhs, storage_union& rhs) noexcept
        {
            std::swap(lhs.nonlocal, rhs.nonlocal);
        }
    };

    /// \brief Storage helpers for types that fit in `any`'s predefined storage (require extra heap allocation)
    ///
    /// \tparam T type of the value held in storage
    template<typename T>
    struct local_storage_helpers // NOLINT(readability-identifier-naming) -- internal struct, keeping std naming format
    {
        static void destroy(storage_union& storage) noexcept
        {
            reinterpret_cast<T*>(&storage.local)->~T();
        }

        static void copy(const storage_union& src, storage_union& dest)
        {
            new (&dest.local) T(reinterpret_cast<const T&>(src.local));
        }

        static void move(storage_union& src, storage_union& dest) noexcept
        {
            new (&dest.local) T(std::move(reinterpret_cast<T&>(src.local)));
            destroy(src);
        }

        static void swap(storage_union& lhs, storage_union& rhs) noexcept
        {
            storage_union tmp_storage;
            move(rhs, tmp_storage);
            move(lhs, rhs);
            move(tmp_storage, lhs);
        }
    };

    /// \brief Template conditional to determine whether we can store the value in local storage or requires heap allocation
    ///
    /// In order to be stored locally, the type of the value must:
    /// - have it's move contructor marked nothrow (otherwise it can leave the storage in an invalid state)
    /// - fit in terms of space in the local storage
    /// - fit in terms of memory alignment in the local storage
    ///
    /// \tparam Type we're querying for allocation requirement
    template<typename T>
    struct requires_allocation : // NOLINT(readability-identifier-naming) -- internal struct, keeping std naming format
        std::integral_constant<bool,
                !(std::is_nothrow_move_constructible<T>::value
                  && sizeof(T) <= sizeof(storage_union::local)
                  && std::alignment_of<T>::value <= std::alignment_of<storage_union::local_storage_t>::value)>
    {};

    /// \brief WHERE THE MAGIC HAPPENS
    ///
    /// This template function gets instantiated once for every type and contains a static variable (also initialized only once) which contains
    /// all the functions needed to handle storage. When trying to figure out if an `any` instance contains a value of type T, the pointer of that `any`'s
    /// strorage helperes is compared to the static variable `helpers` of the type we're trying to check.
    /// The function returns an address to such storage helpers which gets bound to the `any` instance.
    ///
    /// \tparam T
    ///
    /// \return the storage helpers for the wrapped type.
    template<typename T>
    static storage_helpers_t* storage_helpers_for_type()
    {
        using StorageHelpersType = typename std::conditional<requires_allocation<T>::value, nonlocal_storage_helpers<T>, local_storage_helpers<T>>::type;
        static storage_helpers_t helpers = {
            StorageHelpersType::destroy,
            StorageHelpersType::copy, 
            StorageHelpersType::move,
            StorageHelpersType::swap,
        };
        return &helpers;
    }

    /// \name friend declarations for any_cast.
    ///
    /// The functions differ on const-ness only.
    /// They take a pointer to the `any` instance and return a pointer to the stored type if it matches the provided one, nullptr otherwise.
    /// \{
    template<typename T>
    friend const T* any_cast(const any* operand) noexcept;

    template<typename T>
    friend T* any_cast(any* operand) noexcept;
    ///  \}

    /// \name actual casting functions for both const & non-const pointers
    /// \{
    template<typename T>
    const T* cast() const noexcept
    {
        return requires_allocation<typename std::decay<T>::type>::value?
            reinterpret_cast<const T*>(storage_.nonlocal) :
            reinterpret_cast<const T*>(&storage_.local);
    }

    template<typename T>
    T* cast() noexcept
    {
        return requires_allocation<typename std::decay<T>::type>::value?
            reinterpret_cast<T*>(storage_.nonlocal) :
            reinterpret_cast<T*>(&storage_.local);
    }
    ///  \}

    /// \name private class members
    /// \{
    storage_union storage_;
    storage_helpers_t*  storage_helpers_{nullptr};
    ///  \}

    /// \name actual value constructor functions.
    ///
    /// A tempated-type-condition is used to ensure the correct constructor is called (by means of SFINAE)
    /// according to the type of storage required by the type.
    /// If the value fits in local storage, in-placement new is used. Otherwise, regular new is called and memory is allocated.
    /// \{
    template<typename ValueType, typename T>
    typename std::enable_if<requires_allocation<T>::value>::type do_construct(ValueType&& value)
    {
        storage_.nonlocal = new T(std::forward<ValueType>(value));
    }

    template<typename ValueType, typename T>
    typename std::enable_if<!requires_allocation<T>::value>::type do_construct(ValueType&& value)
    {
        new (&storage_.local) T(std::forward<ValueType>(value));
    }
    ///  \}

    /// \brief Constructs an object of the decayed type, into the correct storage type, and sets the appropriate helpers
    ///
    /// \tparam ValueType Type of value
    /// \param value Value to store
    template<typename ValueType>
    void construct(ValueType&& value)
    {
        using T = typename std::decay<ValueType>::type;
        this->storage_helpers_ = storage_helpers_for_type<T>();
        do_construct<ValueType,T>(std::forward<ValueType>(value));
    }
};

/// \name any_cast template functions.
///
/// These functions accept a (const or not) pointer to the `any` instance, and a type (via template arguments).
/// They return a pointer to the held item if the supplied type matches the one of the stored value or nullptr
/// if the type is different of the `any` instance is empty.
///
/// \{
template<typename ValueType>
inline const ValueType* any_cast(const any* operand) noexcept
{
    using T = typename std::decay<ValueType>::type;
    if (operand && operand->storage_helpers_ == any::storage_helpers_for_type<T>()) {
        return operand->cast<ValueType>();
    }
    return nullptr;
}

template<typename ValueType>
inline ValueType* any_cast(any* operand) noexcept
{
    using T = typename std::decay<ValueType>::type;
    if (operand && operand->storage_helpers_ == any::storage_helpers_for_type<T>()) {
        return operand->cast<ValueType>();
    }
    return nullptr;
}
///  \}

/// \brief Swap implementation to called by ADL (as long as std::swap is brought into the namespace with `using`)
///
/// \param lhs
/// \param rhs
inline void swap(any& lhs, any& rhs) noexcept
{
    lhs.swap(rhs);
}

} // namespace backports
} // namespace foundation
} // namespace splitio

#endif
