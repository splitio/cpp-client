#ifndef MPSPP_HTTP_COMMONS_HEADERS
#define MPSPP_HTTP_COMMONS_HEADERS

#include <iterator>
#include <map>
#include <ostream>
#include <type_traits>

namespace splitio {
namespace foundation {
namespace http {

namespace detail {

template <bool...> struct bool_pack;
template <bool... V>
using all_true = std::is_same<bool_pack<true, V...>, bool_pack<V..., true>>;


/// \brief Custom iterator warpper for the underlying container used in the headers class
///
/// \tparam NativeIt    Concrete iterator used by the underlying container.
template<typename NativeIt>
class HeaderIterator
{
    public:
    using underlying_it_t = NativeIt;
    using reference_t = typename underlying_it_t::reference;

    explicit HeaderIterator(const underlying_it_t& it) : it_{it} {}
    explicit HeaderIterator(underlying_it_t&& it)      : it_{std::move(it)} {}

    reference_t operator*() { return *it_; }
    HeaderIterator& operator++() { ++it_; return *this; }
    bool operator!=(const HeaderIterator& o) const { return it_ != o.it_; }

    private:
    underlying_it_t it_;
};

} // namespace detail

/// \brief Headers class mapping string -> string
///
/// \tparam Container   Template that generaters container classes capable of mapping string to string
template<template<typename...> class Container>
class BasicHeaders
{
    public:
    using container_t = Container<std::string, std::string>;
    using iterator = detail::HeaderIterator<typename container_t::iterator>;
    using const_iterator = detail::HeaderIterator<typename container_t::const_iterator>;

    explicit BasicHeaders() = default;

    BasicHeaders(std::initializer_list<std::pair<const std::string, std::string>> il) :
        headers_{il}
    {}

    /// \brief  Get the value for a specific header
    ///
    /// \param  name name of the header to fetch
    ///
    /// \return the value of the requested header
    const std::string& get(const std::string& name) const
    {
        auto it{headers_.find(name)};
        if (it == headers_.end()) {
            return HeaderNotFound;
        }
        return it->second;
    }

    /// \brief Returns whether the Header container is empty
    ///
    /// \return true if there are no headers
    bool empty() const
    {
        return headers_.empty();
    }

    /// \brief Returns the number of headers
    ///
    /// \return header count
    size_t size() const
    {
        return headers_.size();
    }

    /// \brief Sets a specific header to a certain value
    ///
    /// \param name     Header name
    /// \param value    Header value
    void set(std::string name, std::string value)
    {
        headers_.emplace(std::move(name), std::move(value));
    }

    /// \brief Removes all current headers from the container
    void clear()
    {
        headers_.clear();
    }

    /// \name Iterator functions
    /// \{
    iterator begin()                { return iterator{headers_.begin()}; }
    iterator end()                  { return iterator{headers_.end()}; }
    const_iterator begin()  const   { return const_iterator{headers_.cbegin()}; }
    const_iterator end()    const   { return const_iterator{headers_.cend()}; }
    const_iterator cbegin() const   { return const_iterator{headers_.cbegin()}; }
    const_iterator cend()   const   { return const_iterator{headers_.cend()}; }
    /// \}

    private:

    static const std::string HeaderNotFound;
    container_t headers_;
};

/// \brief Constant representing a not-found header (empty string)
template<template<typename...> class Container>
const std::string BasicHeaders<Container>::HeaderNotFound;

/// \brief Headers output stream writer
///
/// \param os       output stream to write to
/// \param headers  headers to write
///
/// \return a reference to the ostream provided
template<template<typename...> class Container>
inline std::ostream& operator<<(std::ostream& os, const BasicHeaders<Container>& headers)
{
    if (headers.empty()) {
        return os << "{}";
    }

    os << "{\n";
    for (const auto& item : headers) {
        os << '\t' << item.first << ": " << item.second << '\n';
    }
    return os << "}";
}

using Headers = BasicHeaders<std::map>;

} // namespace http
} // namespace foundation
} // namespace splitio

#endif
