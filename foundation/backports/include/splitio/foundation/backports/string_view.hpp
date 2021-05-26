#ifndef SPLITIO_UTIL_STRING_VIEW_HPP
#define SPLITIO_UTIL_STRING_VIEW_HPP

#define NOMINMAX

#include <algorithm>  // std::
#include <string>     // std::char_traits
#include <ostream>    // std::basic_ostream
#include <cstddef>    // std::size_t
#include <memory>     // std::allocator
#include <stdexcept>  // std::out_of_range
#include <iterator>   // std::reverse_iterator

namespace splitio {
namespace foundation {
namespace backports {

template<typename CharT, typename Traits = std::char_traits<CharT>>
class basic_string_view final // NOLINT(readability-identifier-naming) -- honouring original std name
{
    public:
    using char_type               = CharT;
    using traits_type             = Traits;
    using size_type               = std::size_t;
    using value_type              = CharT;
    using reference               = value_type&;
    using const_reference         = const value_type&;
    using pointer                 = value_type*;
    using const_pointer           = const value_type*;
    using iterator                = const CharT*;
    using const_iterator          = const CharT*;
    using reverse_iterator        = std::reverse_iterator<iterator>;
    using const_reverse_iterator  = std::reverse_iterator<const_iterator>;
  
    static constexpr size_type npos = size_type(-1); // NOLINT(readability-identifier-naming) -- honouring original std name
  
    /// \brief Default constructor
    constexpr basic_string_view() noexcept = default;
  
    /// \brief Copy constructor
    ///
    /// \param other the string view being copied
    constexpr basic_string_view(const basic_string_view& other) noexcept = default;
  
    /// \brief Move constructor
    ///
    /// \param other string_view we're moving from
    constexpr basic_string_view(basic_string_view&& other) noexcept = default;

    /// \brief from-std::string constructor
    ///
    /// \param str string we're constructing from
    template<typename Allocator>
    basic_string_view(const std::basic_string<CharT,Traits,Allocator>& str) noexcept : // NOLINT(google-explicit-constructor) -- implicit allowed here
        buffer_(str.c_str()),
        size_(str.size()) {}

    /// \brief from-const char* constructor
    ///
    /// \param str char sequence we're constructing from
    constexpr basic_string_view(const char_type* str) noexcept : // NOLINT(google-explicit-constructor) -- implicit allowed here
        buffer_(str),
        size_(traits_type::length(str)) {}
  
    /// \brief from-char* + size constructor
    ///
    /// \param str pointer to a char sequence/array
    /// \param count numer of items in the sequence
    constexpr basic_string_view(const char_type* str, size_type count) noexcept :
        buffer_(str),
        size_(count) {}
  
    /// \brief Default assignment operator
    ///
    /// \param view string_view to assign from
    /// \return reference to this
    basic_string_view& operator=(const basic_string_view& view) = default;

    /// \brief Returns the numer of items in the sequence
    ///
    /// \return the number of items in thes sequence
    constexpr size_type size() const noexcept
    {
        return size_;
    }

    /// \copydoc basic_string_view::size
    constexpr size_type length() const noexcept
    {
        return size();
    }

    /// \brief maximum number of items a string_view can contain
    ///
    /// \return Maximum number of characters
    constexpr size_type max_size() const noexcept
    {
        return npos - 1;
    }  

    /// \brief returns true if there's no buffer or no items in the buffer
    ///
    /// \return whether the sic_string_view is empty
    constexpr bool empty() const noexcept
    {
        return size_ == 0;
    }

    /// \brief Returns a read-only pointer to the underlying buffer
    ///
    /// \return pointer to the underlying CharT buffer
    constexpr const char_type* c_str() const noexcept
    {
        return buffer_;
    }
  
    /// \copydoc basic_string_view::c_str
    constexpr const char_type* data() const noexcept
    {
        return buffer_;
    }

    /// \brief read-only reference to the chart at pos (no boundaries checking)
    ///
    /// \param pos the index to access
    /// \return const reference to the character
    constexpr const_reference operator[](size_type pos) const noexcept
    {
        return buffer_[pos];
    }

    /// \brief read-only reference to the chart at pos (with boundaries checking) 
    ///
    /// \param pos the index to access
    /// \return const reference to the character
    constexpr const_reference at(size_type pos) const
    {
        return pos < size_ ? buffer_[pos] : throw std::out_of_range("Input out of range in basic_string_view::at"), buffer_[pos];
    }

    /// \brief const reference to the first CharT. Buffer must not be empty!
    ///
    /// \return const reference to the first character in the buffer
    constexpr const_reference front() const noexcept
    {
        return *buffer_;
    }
  
    /// \brief const reference to the last item in the sequence. Buffer must not be empty!
    ///
    /// \return const reference to the last character of the string
    constexpr const_reference back() const noexcept
    {
        return buffer_[size_-1];
    } 

    /// \brief Moves the start of the view forward by n characters.
    ///
    /// The behavior is undefined if n > size().
    ///
    /// \param n number of characters to remove from the start of the view
    void remove_prefix(size_type n) noexcept
    {
        buffer_ += n, size_ -= n;
    }  

    /// \brief Moves the end of the view back by n characters.
    ///
    /// The behavior is undefined if n > size().
    ///
    /// \param n number of characters to remove from the end of the view
    void remove_suffix(size_type n) noexcept
    {
        size_ -= n;
    } 

    /// \brief Exchanges the view with that of v.
    ///
    /// \param v view to swap with
    void swap(basic_string_view& v) noexcept
    {
        using std::swap;
        swap(size_,v.size_);
        swap(buffer_,v.buffer_);
    }

    /// \brief create a std::string (copying the data in the current buffer)
    ///
    /// \tparam Allocator in case it's needed (defaults to std::allocator)
    /// \param a Allocator instance
    ///
    /// \return a std::string with a copy of the underlying CharT buffer.
    template<class Allocator = std::allocator<CharT>>
    constexpr std::basic_string<CharT, Traits, Allocator> to_string(const Allocator& a = Allocator()) const
    {
        return std::basic_string<CharT,Traits,Allocator>(buffer_, size_, a);
    }

    /// \brief explicit conversion operator for std::string type
    template<class Allocator>
    explicit constexpr operator std::basic_string<CharT, Traits, Allocator>() const
    {
        return std::basic_string<CharT,Traits,Allocator>(buffer_, size_);
    }

    /// \brief copies content from the underlying buffer into a destination CharT* buffer
    ///
    /// \param destination buffer
    /// \param number of CharTs to copy
    /// \param starting position
    size_type copy(char_type* dest, size_type count = npos, size_type pos = 0 ) const
    {
        if(pos >= size_) {
            throw std::out_of_range("Index out of range in basic_string_view::copy");
        }
        const size_type rcount = std::min(size_ - pos, count + 1); // copy at most size - pos characters
        std::copy(buffer_ + pos, buffer_ + pos + rcount, dest);
        return rcount;
    }

    /// \brief returns a string_view of a portion of the current one
    ///
    /// \param pos starting position
    /// \param len substring length
    /// \return new string view of the substring requested
    basic_string_view substr(size_t pos = 0, size_t len = npos) const
    {
        if (pos > size()) {
            throw std::out_of_range("Index out of range in basic_string_view::substr");
        }
        return basic_string_view(buffer_ + pos, std::min(len, size_ - pos));
    }  
  
    /// \brief comparison functions between this string view (or substr of it) and other string-like types
    ///
    /// \return negative value if this view is less than the other character sequence
    ///         zero if the both character sequences are equal, 
    ///         positive value if this view is greater than the other character sequence.
    /// \{
    int compare(basic_string_view v) const noexcept
    {
        const size_type rlen = std::min(size_,v.size_);
        const int compare = Traits::compare(buffer_,v.buffer_,rlen);
        return (compare ? compare : (size_ < v.size_ ? -1 : (size_ > v.size_ ? 1 : 0)));
    }

    int compare(size_type pos, size_type count, basic_string_view v) const
    {
      return substr(pos,count).compare(v);
    }
  
    int compare(size_type pos1, size_type count1, basic_string_view v, size_type pos2, size_type count2) const
    {
        return substr(pos1,count1).compare(v.substr(pos2,count2));
    }
 
    int compare(const char_type* s) const
    {
        return compare(basic_string_view<CharT,Traits>(s));
    }
 
    int compare(size_type pos, size_type count, const char_type* s) const
    {
        return substr(pos, count).compare(basic_string_view<CharT,Traits>(s));
    }
 
    int compare(size_type pos, size_type count1, const char_type* s, size_type count2) const
    {
        return substr(pos, count1).compare(basic_string_view<CharT,Traits>(s, count2));
    }
    /// \}
 
    /// \brief find operations that accept various string-like objects/parameter sets
    /// 
    /// \return position of the found string. ::npos if it's not found.
    /// \{
    size_type find(basic_string_view v, size_type pos = 0) const
    {
        // Can't find a substring if the substring is bigger than this
        if (pos > size()) {
            return npos;
        }
        if ((pos + v.size()) > size()) {
            return npos;
        }
      
        const auto offset = pos;
        const auto increments = size() - v.size();
      
        for (auto i = 0U; i <= increments; ++i) {
            const auto j = i + offset;
            if (substr(j, v.size()) == v) {
                return j;
            }
        }
        return npos;
    } 

    size_type find(char_type c, size_type pos = 0) const
    {
        return find(basic_string_view<CharT,Traits>(&c, 1), pos);
    }

    size_type find(const char_type* s, size_type pos, size_type count) const
    {
        return find(basic_string_view<CharT,Traits>(s, count), pos);
    }
 
    size_type find(const char_type* s, size_type pos = 0) const
    {
        return find(basic_string_view<CharT,Traits>(s), pos);
    }
    /// \}

    /// \brief reverse-find operations that accept various string-like objects/parameter sets
    /// 
    /// \return position of the found string. ::npos if it's not found.
    /// \{
    size_type rfind(basic_string_view v, size_type pos = npos) const
    {
        if (empty()) {
            return v.empty() ? 0U : npos;
        }
        if (v.empty()) {
            return std::min(size() - 1, pos);
        }
        if (v.size() > size()) {
            return npos;
        }
      
        auto i = std::min(pos, (size() - v.size()));
        while (i != npos) {
            if (substr(i, v.size()) == v) {
                return i;
            }
            --i;
        }
      
        return npos;
    }

    size_type rfind(char_type c, size_type pos = npos) const
    {
        return rfind(basic_string_view<CharT,Traits>(&c, 1), pos);
    }
 
    size_type rfind(const char_type* s, size_type pos, size_type count) const
    {
        return rfind(basic_string_view<CharT,Traits>(s, count), pos);
    }
  
    size_type rfind(const char_type* s, size_type pos = npos) const
    {
        return rfind(basic_string_view<CharT,Traits>(s), pos);
    }
    /// \}

    /// \brief find-first-of operations that accept various string-like objects/parameter sets
    /// 
    /// \return position of the found string. ::npos if it's not found.
    /// \{
    size_type find_first_of(basic_string_view v, size_type pos = 0) const
    {
        const auto max_index = size();
        for (auto i = pos; i < max_index;  ++i) {
            if (is_one_of(buffer_[i],v)) {
                return i;
            }
        }
        return npos;
    }
  
    size_type find_first_of(char_type c, size_type pos = 0) const
    {
        return find_first_of(basic_string_view<CharT,Traits>(&c, 1), pos);
    }
  
    size_type find_first_of(const char_type* s, size_type pos, size_type count) const
    {
        return find_first_of(basic_string_view<CharT,Traits>(s, count), pos);
    }

    size_type find_first_of(const char_type* s, size_type pos = 0) const
    {
        return find_first_of(basic_string_view<CharT,Traits>(s), pos);
    }
    /// \}
  
    /// \brief find-last-of operations that accept various string-like objects/parameter sets
    /// 
    /// \return position of the found string. ::npos if it's not found.
    /// \{
    size_type find_last_of(basic_string_view v, size_type pos = npos) const
    {
        if (empty()) {
            return npos;
        }
        const auto max_index = std::min(size() - 1, pos);
        for (auto i = 0U; i <= max_index;  ++i) {
            const auto j = max_index - i;
      
            if (is_one_of(buffer_[j],v)) {
                return j;
            }
        }
        return npos;
    }

    size_type find_last_of(char_type c, size_type pos = npos) const
    {
        return find_last_of(basic_string_view<CharT,Traits>(&c, 1), pos);
    }

    size_type find_last_of(const char_type* s, size_type pos, size_type count) const
    {
        return find_last_of(basic_string_view<CharT,Traits>(s, count), pos);
    }

  
    size_type find_last_of(const char_type* s, size_type pos = npos) const
    {
        return find_last_of(basic_string_view<CharT,Traits>(s), pos);
    }
    /// \}

    /// \brief find-first-not-of operations that accept various string-like objects/parameter sets
    /// 
    /// \return position of the found string. ::npos if it's not found.
    /// \{
    size_type find_first_not_of(basic_string_view v, size_type pos = 0) const
    {
        const auto max_index = size();
        for (auto i = pos; i < max_index;  ++i) {
            if (!is_one_of(buffer_[i],v)) {
                return i;
            }
        }
        return npos;
    }
  
    size_type find_first_not_of(char_type c, size_type pos = 0) const
    {
        return find_first_not_of(basic_string_view<CharT,Traits>(&c, 1), pos);
    }

    size_type find_first_not_of(const char_type* s, size_type pos, size_type count) const
    {
        return find_first_not_of(basic_string_view<CharT,Traits>(s, count), pos);
    }

    size_type find_first_not_of(const char_type* s, size_type pos = 0) const
    {
        return find_first_not_of(basic_string_view<CharT,Traits>(s), pos);
    }
    /// \}

    size_type find_last_not_of(basic_string_view v, size_type pos = npos) const
    {
        if (empty()) {
            return npos;
        }
        const auto max_index = std::min(size() - 1, pos);
        for (auto i = 0U; i <= max_index;  ++i) {
            const auto j = max_index - i;
            if (!is_one_of(buffer_[j],v)) {
                return j;
            }
        }
        return npos;
    }

    size_type find_last_not_of(char_type c, size_type pos = npos) const
    {
        return find_last_not_of(basic_string_view<CharT,Traits>(&c, 1), pos);
    }

    size_type find_last_not_of(const char_type* s, size_type pos, size_type count) const
    {
        return find_last_not_of(basic_string_view<CharT,Traits>(s, count), pos);
    }

  
    size_type find_last_not_of(const char_type* s, size_type pos = npos) const
    {
        return find_last_not_of(basic_string_view<CharT,Traits>(s), pos);
    }

    /// \{
    /// \brief Iterators. All constant, even the ones not starting with `c`
    ///
    /// \return const iterator of desired flavor
    const_iterator begin() const noexcept
    {
        return buffer_;
    }

    const_iterator cbegin() const noexcept
    {
        return begin();
    }
  
    const_iterator end() const noexcept
    {
        return buffer_ + size_;
    }

    const_iterator cend() const noexcept
    {
        return end();
    }

    const_reverse_iterator rbegin() const noexcept
    {
        return const_reverse_iterator{end()};
    }

    const_reverse_iterator rend() const noexcept
    {
        return const_reverse_iterator{begin()};
    }

    const_reverse_iterator crbegin() const noexcept
    {
        return rbegin();
    }

    const_reverse_iterator crend() const noexcept
    {
        return crend();
    }
    /// \}
  
    private:
    const char_type* buffer_{nullptr};
    size_type        size_{0};
  
    /// \brief Checks whether \p c is one of the characters in \p str
    ///
    /// \param c the character to check
    /// \param str the characters to compare against
    /// \return true if \p c is one of the characters in \p str
    static bool is_one_of(CharT c, basic_string_view str)
    {
        return std::any_of(str.cbegin(), str.cend(), [c](CharT s){ return s == c; });
    }
};

using string_view    = basic_string_view<char>;
using wstring_view   = basic_string_view<wchar_t>;
using u16string_view = basic_string_view<char16_t>;
using u32string_view = basic_string_view<char32_t>;

/// \brief Overload for ostream output of basic_string_view
///
/// \param o   The output stream to print to
/// \param str the string to print
/// \return reference to the output stream
template<typename CharT, typename Traits>
std::basic_ostream<CharT,Traits>& operator<<(std::basic_ostream<CharT,Traits>& o, const basic_string_view<CharT,Traits>& str)
{
    o.write(str.data(), static_cast<std::streamsize>(str.size()));
    return o;
}

template<typename CharT, typename Traits>
inline void swap(basic_string_view<CharT,Traits>& lhs, basic_string_view<CharT,Traits>& rhs) noexcept
{
    lhs.swap(rhs);
}

/// \brief equality opearator overloads
/// \{
template<typename CharT, typename Traits>
inline bool operator==(const basic_string_view<CharT,Traits>& lhs, const basic_string_view<CharT,Traits>& rhs) noexcept
{
    return lhs.compare(rhs) == 0;
}

template<typename CharT, typename Traits>
inline bool operator==(basic_string_view<CharT,Traits> lhs, const CharT* rhs) noexcept
{
    return lhs == basic_string_view<CharT,Traits>(rhs);
}

template<typename CharT, typename Traits>
inline bool operator==(const CharT* lhs, const basic_string_view<CharT,Traits>& rhs) noexcept
{
    return basic_string_view<CharT,Traits>(lhs) == rhs;
}

template<typename CharT, typename Traits, typename Allocator>
inline bool operator==(const std::basic_string<CharT,Traits,Allocator>& lhs, const basic_string_view<CharT,Traits>& rhs)
{
    return basic_string_view<CharT,Traits>(lhs) == rhs;
}

template<typename CharT, typename Traits, typename Allocator>
inline bool operator==(const basic_string_view<CharT,Traits>& lhs, const std::basic_string<CharT,Traits,Allocator>& rhs)
{
    return lhs == basic_string_view<CharT,Traits>(rhs);
}

template<typename CharT, typename Traits>
inline bool operator!=(const basic_string_view<CharT,Traits>& lhs, const basic_string_view<CharT,Traits>& rhs) noexcept
{
    return lhs.compare(rhs) != 0;
}

template<typename CharT, typename Traits>
inline bool operator!=(const basic_string_view<CharT,Traits>& lhs, const CharT* rhs) noexcept
{
    return lhs != basic_string_view<CharT,Traits>(rhs);
}

template<typename CharT, typename Traits>
inline bool operator!=(const CharT* lhs, const basic_string_view<CharT,Traits>& rhs) noexcept
{
    return basic_string_view<CharT,Traits>(lhs) != rhs;
}

template<typename CharT, typename Traits, typename Allocator>
inline bool operator!=(const std::basic_string<CharT,Traits,Allocator>& lhs, const basic_string_view<CharT,Traits>& rhs)
{
    return basic_string_view<CharT,Traits>(lhs) != rhs;
}

template<typename CharT, typename Traits, typename Allocator>
inline bool operator!=(const basic_string_view<CharT,Traits>& lhs, const std::basic_string<CharT,Traits,Allocator>& rhs)
{
    return lhs != basic_string_view<CharT,Traits>(rhs);
}
/// \}

/// \brief less-than operator overloads
/// \{
template<typename CharT, typename Traits>
inline bool operator<(const basic_string_view<CharT,Traits>& lhs, const basic_string_view<CharT,Traits>& rhs) noexcept
{
    return lhs.compare(rhs) < 0;
}

template<typename CharT, typename Traits>
inline bool operator<(const basic_string_view<CharT,Traits>& lhs, const CharT* rhs) noexcept
{
    return lhs < basic_string_view<CharT,Traits>(rhs);
}

template<typename CharT, typename Traits>
inline bool operator<(const CharT* lhs, const basic_string_view<CharT,Traits>& rhs) noexcept
{
    return basic_string_view<CharT,Traits>(lhs) < rhs;
}

template<typename CharT, typename Traits, typename Allocator>
inline bool operator<(const std::basic_string<CharT,Traits,Allocator>& lhs, const basic_string_view<CharT,Traits>& rhs)
{
    return basic_string_view<CharT,Traits>(lhs) < rhs;
}

template<typename CharT, typename Traits, typename Allocator>
inline bool operator<(const basic_string_view<CharT,Traits>& lhs, const std::basic_string<CharT,Traits,Allocator>& rhs)
{
    return lhs < basic_string_view<CharT,Traits>(rhs);
}
/// \}

/// \brief greater-than operator overloads
/// \{
template<typename CharT, typename Traits>
inline bool operator>(const basic_string_view<CharT,Traits>& lhs, const basic_string_view<CharT,Traits>& rhs) noexcept
{
    return lhs.compare(rhs) > 0;
}

template<typename CharT, typename Traits>
inline bool operator>(const basic_string_view<CharT,Traits>& lhs, const CharT* rhs) noexcept
{
    return lhs > basic_string_view<CharT,Traits>(rhs);
}

template<typename CharT, typename Traits>
inline bool operator>(const CharT* lhs, const basic_string_view<CharT,Traits>& rhs) noexcept
{
    return basic_string_view<CharT,Traits>(lhs) > rhs;
}

template<typename CharT, typename Traits, typename Allocator>
inline bool operator>(const std::basic_string<CharT,Traits,Allocator>& lhs, const basic_string_view<CharT,Traits>& rhs)
{
    return basic_string_view<CharT,Traits>(lhs) > rhs;
}

template<typename CharT, typename Traits, typename Allocator>
inline bool operator>(const basic_string_view<CharT,Traits>& lhs, const std::basic_string<CharT,Traits,Allocator>& rhs)
{
    return lhs > basic_string_view<CharT,Traits>(rhs);
}
/// \}

/// \brief less-than-or-equal operator overloads
/// \{
template<typename CharT, typename Traits>
inline bool operator<=(const basic_string_view<CharT,Traits>& lhs, const basic_string_view<CharT,Traits>& rhs) noexcept
{
    return lhs.compare(rhs) <= 0;
}

template<typename CharT, typename Traits>
inline bool operator<=(const basic_string_view<CharT,Traits>& lhs, const CharT* rhs) noexcept
{
    return lhs <= basic_string_view<CharT,Traits>(rhs);
}

template<typename CharT, typename Traits>
inline bool operator<=(const CharT* lhs, const basic_string_view<CharT,Traits>& rhs) noexcept
{
    return basic_string_view<CharT,Traits>(lhs) <= rhs;
}

template<typename CharT, typename Traits, typename Allocator>
inline bool operator<=(const std::basic_string<CharT,Traits,Allocator>& lhs, const basic_string_view<CharT,Traits>& rhs)
{
    return basic_string_view<CharT,Traits>(lhs) <= rhs;
}

template<typename CharT, typename Traits, typename Allocator>
inline bool operator<=(const basic_string_view<CharT,Traits>& lhs, const std::basic_string<CharT,Traits,Allocator>& rhs)
{
    return lhs <= basic_string_view<CharT,Traits>(rhs);
}
/// \}

/// \brief greater-than-or-equal operator overloads
/// \{
template<typename CharT, typename Traits>
inline bool operator>=(const basic_string_view<CharT,Traits>& lhs, const basic_string_view<CharT,Traits>& rhs) noexcept
{
    return lhs.compare(rhs) >= 0;
}

template<typename CharT, typename Traits>
inline bool operator>=(const basic_string_view<CharT,Traits>& lhs, const CharT* rhs) noexcept
{
    return lhs >= basic_string_view<CharT,Traits>(rhs);
}

template<typename CharT, typename Traits>
inline bool operator>=(const CharT* lhs, const basic_string_view<CharT,Traits>& rhs) noexcept
{
    return basic_string_view<CharT,Traits>(lhs) >= rhs;
}

template<typename CharT, typename Traits, typename Allocator>
inline bool operator>=(const std::basic_string<CharT,Traits,Allocator>& lhs, const basic_string_view<CharT,Traits>& rhs)
{
    return basic_string_view<CharT,Traits>(lhs) >= rhs;
}

template<typename CharT, typename Traits, typename Allocator>
inline bool operator>=(const basic_string_view<CharT,Traits>& lhs, const std::basic_string<CharT,Traits,Allocator>& rhs)
{
    return lhs >= basic_string_view<CharT,Traits>(rhs);
}
/// \}

template<typename CharT, typename Traits>
constexpr typename basic_string_view<CharT, Traits>::size_type basic_string_view<CharT, Traits>::npos; // NOLINT(readability-identifier-naming)

} // namespace backports
} // namespace foundation
} // namespace splitio

#endif // SPLITIO_UTIL_STRING_VIEW_HPP
