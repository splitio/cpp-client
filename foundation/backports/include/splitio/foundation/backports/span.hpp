#ifndef SPLITIO_UTIL_SPAN_HPP
#define SPLITIO_UTIL_SPAN_HPP

#include <array>
#include <cstdint>
#include <limits>

#include "type_traits.hpp"
#include "helpers.hpp"

namespace splitio {
namespace foundation {
namespace backports {

template <typename ElementType>
class span;

namespace internal {

/// \brief  implementation of span's reference storage
///
/// @tparam E   type of items stored in span
template <typename E>
struct span_storage // NOLINT(readability-identifier-naming) -- honouring original std name convetions
{
    constexpr span_storage() noexcept = default;
    constexpr span_storage(E* p_ptr, std::size_t p_size) noexcept : ptr(p_ptr), size(p_size) {}

    E* ptr = nullptr;
    std::size_t size = 0;
};

/// \brief  meta-function to determine at compile time if a certain type is a Span
/// \{
template <typename>
struct is_span : std::false_type {}; // NOLINT(readability-identifier-naming) -- honouring original std name convetions

template <typename T>
struct is_span<span<T>> : std::true_type {}; // NOLINT(readability-identifier-naming) -- honouring original std name convetions
/// \}

/// \brief  meta-helper to determine if a certain tpe is an array at compile time
/// \{
template <typename>
struct is_std_array : std::false_type {}; // NOLINT(readability-identifier-naming) -- honouring original std name convetions

template <typename T, std::size_t N>
struct is_std_array<std::array<T, N>> : std::true_type {}; // NOLINT(readability-identifier-naming) -- honouring original std name convetions
/// \}

/// \brief  meta-helper to determine if T has .data() && .size() members
/// \{
template <typename, typename = void>
struct has_size_and_data : std::false_type {}; // NOLINT(readability-identifier-naming) -- honouring original std name convetions

template <typename T>
struct has_size_and_data<T, backports::void_t<decltype(backports::size(std::declval<T>())),
                                              decltype(backports::data(std::declval<T>()))>>
    : std::true_type {};
/// \}


/// \brief  meta-helper to determine at compile time if a type is a Container other than std::array && span
///
/// @tparam C   container type
/// @tparam U   container type without const/volatile/reference qualifiers
template <typename C, typename U = backports::uncvref_t<C>>
struct is_container // NOLINT(readability-identifier-naming) -- honouring original std name convetions
{
    static constexpr bool value = // NOLINT(readability-identifier-naming) -- honouring original std name convetions
        !is_span<U>::value && !is_std_array<U>::value &&
        !std::is_array<U>::value && has_size_and_data<C>::value;
};

/// \brief  Alias of template STL template metahelper to remove pointer qualifier
///
/// @tparam Type we're removing pointer qualifier from
template <typename T>
using remove_pointer_t = typename std::remove_pointer<T>::type;

/// \brief  template meta-helper to determine if the type of elements from a collection is compatible with another one
/// \{
template <typename, typename, typename = void>
struct is_container_element_type_compatible : std::false_type {}; // NOLINT(readability-identifier-naming) -- honouring original std name convetions

template <typename T, typename E>
struct is_container_element_type_compatible<T, E, 
    typename std::enable_if<!std::is_same<typename std::remove_cv<decltype(backports::data(std::declval<T>()))>::type, void>::value>::type>
    : std::is_convertible<remove_pointer_t<decltype(backports::data(std::declval<T>()))> (*)[], E (*)[]> {}; // NOLINT(modernize-avoid-c-arrays)
/// \}

/// \brief  template meta-helper to determine if the type's not a forward declaration
/// \{
template <typename, typename = size_t>
struct is_complete : std::false_type {}; // NOLINT(readability-identifier-naming) -- honouring original std name

template <typename T>
struct is_complete<T, decltype(sizeof(T))> : std::true_type {};
/// \}

} // namespace internal

/// \brief  view-type layer over a contiguous sequence of elements
///
/// @tparam ElementType type of elements in the underlying container
template <typename ElementType>
class span {
    static_assert(std::is_object<ElementType>::value, "A span's ElementType must be an object type (not a reference type or void)");
    static_assert(internal::is_complete<ElementType>::value, "A span's ElementType must be a complete type (not a forward declaration)");
    static_assert(!std::is_abstract<ElementType>::value, "A span's ElementType cannot be an abstract class type");

    using storage_type = internal::span_storage<ElementType>;

public:
    // constants and types
    using element_type = ElementType;
    using value_type = typename std::remove_cv<ElementType>::type;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using pointer = element_type*;
    using const_pointer = const element_type*;
    using reference = element_type&;
    using const_reference = const element_type&;
    using iterator = pointer;
    using reverse_iterator = std::reverse_iterator<iterator>;

    /// \brief  Empty constructor with no underlying storage
    constexpr span() noexcept = default;

    /// \brief  Constructor for an array (decayed to pointer) + size
    ///
    /// \param  ptr     pointer to the first element of the array
    /// \param  count   number of items
    constexpr span(pointer ptr, size_type count) : storage_(ptr, count) {}

    /// \brief  Constructor for two pointers indicating start and end of a sequence
    ///
    /// \param  first_elem  pointer to the first element
    /// \param  last_elem   pointer to the last element
    ///
    /// \return 
    constexpr span(pointer first_elem, pointer last_elem) : storage_(first_elem, static_cast<size_t>(last_elem - first_elem)) {}

    /// \brief  Constructor for an array of known size
    ///
    /// @tparam N           size of the array
    /// @tparam ElementType type of elements in the array
    /// \param  &arr        array reference
    template<std::size_t N, typename std::enable_if<internal::is_container_element_type_compatible<
        element_type (&)[N], ElementType>::value, int>::type = 0> // NOLINT(modernize-avoid-c-arrays) -- this IS a wrapper for C arrays
    constexpr span(element_type (&arr)[N]) noexcept : storage_(arr, N) {} // NOLINT(modernize-avoid-c-arrays, google-explicit-constructor) -- implicit allowed here

    /// \brief  Constructor accepting a std::array reference
    ///
    /// @tparam N   size of the std::array
    /// \param  arr std::array reference
    template<std::size_t N, typename std::enable_if<internal::is_container_element_type_compatible<
        std::array<value_type, N>&, ElementType>::value, int>::type = 0>
    span(std::array<value_type, N>& arr) noexcept : storage_(arr.data(), N) {} // NOLINT(google-explicit-constructor) -- implicit constructor allowed here

    /// \brief  Constructor accepting a const std::array reference
    ///
    /// @tparam N   size of the std::array
    /// \param      arr std::array reference
    template<std::size_t N, typename std::enable_if<internal::is_container_element_type_compatible<
        const std::array<value_type, N>&, ElementType>::value, int>::type = 0>
    span(const std::array<value_type, N>& arr) noexcept : storage_(arr.data(), N) {} // NOLINT(google-explicit-constructor) -- implicit constructor allowed here

    /// \brief  Constructor accepting a reference generic container with .data() && .size() members
    ///
    /// @tparam Container   type of the container
    /// \param  cont        reference to container
    template<typename Container, typename std::enable_if<internal::is_container<Container>::value 
        && internal::is_container_element_type_compatible< Container&, ElementType>::value, int>::type = 0>
    constexpr span(Container& cont) : storage_(backports::data(cont), backports::size(cont)) {} // NOLINT(google-explicit-constructor) -- implicit constructor allowed here

    /// \brief  Constructor accepting a const reference generic container with .data() && .size() members
    ///
    /// @tparam Container   type of the container
    /// \param  cont        const-reference to container
    template<typename Container, typename std::enable_if<internal::is_container<Container>::value 
        && internal::is_container_element_type_compatible<const Container&, ElementType>::value, int>::type = 0>
    constexpr span(const Container& cont) : storage_(backports::data(cont), backports::size(cont)) {} // NOLINT(google-explicit-constructor) -- implicit constructor allowed here

    /// \brief Default move constructor 
    ///
    /// \param  other   span to move from
    constexpr span(const span& other) noexcept = default;

    /// \brief  Copy constructor accepting a span of another (compatible type)
    ///
    /// @tparam OtherElementType    type of element of the other span
    /// \param  other               span to copy from
    ///
    /// \return 
    template <typename OtherElementType, typename std::enable_if<std::is_convertible<
        OtherElementType (*)[], ElementType (*)[]>::value, int>::type = 0>  // NOLINT(modernize-avoid-c-arrays) -- this IS a wrapper for C arrays
    constexpr span(const span<OtherElementType>& other) noexcept : storage_(other.data(), other.size()) {} // NOLINT(google-explicit-constructor) -- implicit constructor allowed here

    /// \brief  Default destructor
    ~span() noexcept = default;

    /// \brief  Default copy-assignment operator
    ///
    /// \param  other   span to copy-assign from
    span& operator=(const span& other) noexcept = default;

    /// \brief  Return the first N elements in the span
    ///
    /// \param  count number of elements to return
    ///
    /// \return a span [0..count)
    constexpr span<element_type> first(size_type count) const
    {
        return {data(), count};
    }

    /// \brief  Return the last N elements
    ///
    /// \param  count number elements to include from the end of the span
    ///
    /// \return subspan (count..span.size())
    constexpr span<element_type> last(size_type count) const
    {
        return {data() + (size() - count), count};
    }

    /// \brief  Return a subspan from offset until count
    ///
    /// \param  offset  starting point for the subspan
    /// \param  count   ending point for the subspan
    ///
    /// \return a subspan(offset..offset+count)
    constexpr span<element_type> subspan(size_type offset, size_type count=std::numeric_limits<std::size_t>::max()) const
    {
        return {data() + offset,  count == std::numeric_limits<std::size_t>::max() ? size() - offset : count };
    }

    /// \brief  Returns the number of elements in the span
    ///
    /// \return number of elements in the span
    constexpr size_type size() const noexcept 
    {
        return storage_.size; 
    }

    /// \brief  REturns the size in bytes of the span
    ///
    /// \return size in bytes
    constexpr size_type size_bytes() const noexcept
    {
        return size() * sizeof(element_type);
    }

    /// \brief  returns true if the span containsno elements
    ///
    /// \return trus if the span contains no elements
    constexpr bool empty() const noexcept
    {
        return size() == 0;
    }

    /// \brief  Returns a const-reference to an element (no bounds checking).
    ///
    /// \param  idx index of the element we're trying to access
    ///
    /// \return reference to the item
    constexpr reference operator[](size_type idx) const
    {
        return *(data() + idx);
    }

    /// \brief  Returns a const-reference the first item in the span
    ///
    /// \return reference to the first item in the span
    constexpr reference front() const
    {
        return *data();
    }

    /// \brief  Returns a const-reference the last item in the span
    ///
    /// \return reference to the last item in the span
    constexpr reference back() const
    {
        return *(data() + (size() - 1));
    }

    /// \brief  Return a const pointer to the underlying data
    ///
    /// \return const pointer to underlying data
    constexpr pointer data() const noexcept {
        return storage_.ptr; 
    }

    /// \brief  return a const pointer (used as iterator) to the first element
    ///
    /// \return const pointer to first element 
    constexpr iterator begin() const noexcept {
        return data(); 
    }

    /// \brief  return a const pointer (used as iterator) to the first element
    ///
    /// \return const pointer to first element 
    constexpr iterator end() const noexcept {
        return data() + size(); 
    }

    /// \brief  Returns a reverse_iterator to the last element in the span
    ///
    /// \return reverse_iterator starting on the last element of the span
    reverse_iterator rbegin() const noexcept
    {
        return reverse_iterator(end());
    }

    /// \brief  Returns a reverse_iterator to the begginning of the span (last element in reverse order)
    ///
    /// \return reverse_iterator to the first element in the span
    reverse_iterator rend() const noexcept
    {
        return reverse_iterator(begin());
    }

private:
    storage_type storage_{};
};

} // namespace backports
} // namespace foundation
} // namespace splitio

#endif // SPLITIO_UTIL_SPAN_HPP
