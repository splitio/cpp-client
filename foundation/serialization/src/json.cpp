#include <splitio/foundation/serialization/json.hpp>

#include <splitio/foundation/coreutil/expected.hpp>
#include <splitio/foundation/backports/memory.hpp>

namespace splitio {
namespace foundation {
namespace serialization {
namespace json {

Document::Document(nlohmann::json doc) :
    doc_{{"_w", std::move(doc)}}
{}

Document::Document() :
    doc_{{"_w", nullptr}}
{}

Document Document::empty_array()
{
    return Document{nlohmann::json::array()};
}

Document Document::empty_map()
{
    return Document{nlohmann::json::object()};
}

detail::Reference Document::root()
{
    return detail::Reference{detail::Iterator{doc_.find("_w"), detail::Iterator::Type::None, true}};
}

// Iterator

detail::Iterator::Iterator(it_t it, Type t, bool valid) :
    it_{std::move(it)},
    type_{t},
    valid_{valid}
{}

detail::Iterator& detail::Iterator::operator++()
{
    ++it_;
    return *this;
}

detail::Iterator::reference detail::Iterator::operator*()
{
    return detail::Reference{*this};
}

bool detail::Iterator::operator==(const detail::Iterator& other) const
{
    return it_ == other.it_;
}

bool detail::Iterator::operator!=(const detail::Iterator& other) const
{
    return it_ != other.it_;
}

 // Reference

detail::Reference::Reference(Iterator it) :
    it_{std::move(it)}
{}

detail::Iterator::Type detail::Reference::iterable_type() const
{
    return it_.type_;
}

ExpectedString detail::Reference::key() const
{
    return it_.it_.key();
}

ExpectedString detail::Reference::as_string()
{
    if (!it_.valid_) return coreutil::Unexpected<Error>{Error::InvalidIterator};
    auto& v{it_.it_.value()};
    return (v.is_string())
        ? ExpectedString{v.get<nlohmann::json::string_t>()}
        : coreutil::Unexpected<Error>{Error::TypeMismatch};
}

ExpectedInt detail::Reference::as_int()
{
    if (!it_.valid_) return coreutil::Unexpected<Error>{Error::InvalidIterator};
    auto& v{it_.it_.value()};
    return (v.is_number_integer())
        ? ExpectedInt{v.get<nlohmann::json::number_integer_t>()}
        : coreutil::Unexpected<Error>{Error::TypeMismatch};
}

ExpectedDouble detail::Reference::as_float()
{
    if (!it_.valid_) return coreutil::Unexpected<Error>{Error::InvalidIterator};
    auto& v{it_.it_.value()};
    return (v.is_number_float())
        ? ExpectedDouble{v.get<nlohmann::json::number_float_t>()}
        : coreutil::Unexpected<Error>{Error::TypeMismatch};
}

ExpectedBool detail::Reference::as_bool()
{
    if (!it_.valid_) return coreutil::Unexpected<Error>{Error::InvalidIterator};
    auto& v{it_.it_.value()};
    return (v.is_boolean())
        ? ExpectedBool{v.get<nlohmann::json::boolean_t>()}
        : coreutil::Unexpected<Error>{Error::TypeMismatch};
}

ExpectedIteratorPair detail::Reference::array_its()
{
    if (!it_.valid_) return coreutil::Unexpected<Error>{Error::InvalidIterator};
    using t = detail::Iterator::Type;
    auto& v{it_.it_.value()};
    return (v.is_array())
        ? ExpectedIteratorPair{std::make_pair(detail::Iterator{v.begin(), t::Array, true}, detail::Iterator{v.end(), t::Array, false})}
        : coreutil::Unexpected<Error>{Error::TypeMismatch};
}

// ExpectedConstIteratorPair detail::Reference::array_cits()
// {
//     using t = detail::Iterator::Type;
//     auto& v{it_.it_.value()};
//     return (v.is_array())
//         ? ExpectedConstIteratorPair{std::make_pair(detail::Iterator{v.cbegin(), t::Array}, detail::Iterator{v.cend(), t::Array})}
//         : coreutil::Unexpected<Error>{Error::TypeMismatch};
// }

ExpectedIteratorPair detail::Reference::object_its()
{
    if (!it_.valid_) return coreutil::Unexpected<Error>{Error::InvalidIterator};
    using t = detail::Iterator::Type;
    auto& v{it_.it_.value()};
    return (v.is_object())
        ? ExpectedIteratorPair{std::make_pair(detail::Iterator{v.begin(), t::Object, true}, detail::Iterator{v.end(), t::Object, false})}
        : coreutil::Unexpected<Error>{Error::TypeMismatch};
}

// ExpectedConstIteratorPair detail::Reference::object_cits()
// {
//     using t = detail::Iterator::Type;
//     auto& v{it_.it_.value()};
//     return (v.is_object())
//         ? ExpectedConstIteratorPair{std::make_pair(detail::Iterator{v.cbegin(), t::Object}, detail::Iterator{v.cend(), t::Object})}
//         : coreutil::Unexpected<Error>{Error::TypeMismatch};
// }

ExpectedIterator detail::Reference::get_key(const std::string& key)
{
    if (!it_.valid_) return coreutil::Unexpected<Error>{Error::InvalidIterator};
    auto& v{it_.it_.value()};
    auto it{v.find(key)};
    Iterator::Type t{Iterator::Type::None};
    if (v.is_array())   t = Iterator::Type::Array;
    if (v.is_object())  t = Iterator::Type::Object;
    return detail::Iterator{it, t, it != v.end()};
}

/*
const detail::Iterator detail::Reference::get_key(const std::string& key) const // NOLINT
{
    if (!it_.valid_) return Iterator{it_.it_, detail::Iterator::Type::None, false};
    auto& v{it_.it_.value()};
    auto it{v.find(key)};
    Iterator::Type t{Iterator::Type::None};
    if (v.is_array())   t = Iterator::Type::Array;
    if (v.is_object())  t = Iterator::Type::Object;
    return detail::Iterator{it, t, it != v.end()};
}
*/

template<typename T> coreutil::Expected<T, Error>   as(ExpectedIterator it);
template<> ExpectedBool     as(ExpectedIterator it) { return (*it.result()).as_bool(); }
template<> ExpectedInt      as(ExpectedIterator it) { return (*it.result()).as_int(); }
template<> ExpectedDouble   as(ExpectedIterator it) { return (*it.result()).as_float(); }
template<> ExpectedString   as(ExpectedIterator it) { return (*it.result()).as_string(); }

template<typename T, typename>
coreutil::Expected<T, Error> detail::Reference::get_key_as(const std::string& key)
{
    auto k{get_key(key)};
    if (!k.has_result()) return coreutil::Unexpected<Error>{Error::ElementNotFound};
    return as<T>(std::move(k));
}

template ExpectedBool     detail::Reference::get_key_as<bool>(const std::string& key);
template ExpectedInt      detail::Reference::get_key_as<int64_t>(const std::string& key);
template ExpectedDouble   detail::Reference::get_key_as<double>(const std::string& key);
template ExpectedString   detail::Reference::get_key_as<std::string>(const std::string& key);

detail::Iterator detail::Reference::add_key(const std::string& key)
{
    auto& v{it_.it_.value()};
    v[key] = nullptr;
    return detail::Iterator{v.find(key), Iterator::Type::None, true};
}

detail::Iterator detail::Reference::push_back()
{
    auto& v{it_.it_.value()};
    v.push_back(nullptr);
    auto end{v.end()};
    std::advance(end, -1);
    return detail::Iterator{end, Iterator::Type::None, true};
}

} //namespace json
} //namespace serialization
} // namespace foundation
} // namespace splitio
