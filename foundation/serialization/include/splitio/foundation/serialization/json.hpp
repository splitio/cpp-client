#ifndef SPLITIO_FOUNDATION_SERIALIZATION_JSON_HPP
#define SPLITIO_FOUNDATION_SERIALIZATION_JSON_HPP

#include <string>
#include <splitio/foundation/coreutil/expected.hpp>
#include <nlohmann/json.hpp>
#include <type_traits>

namespace splitio {
namespace foundation {
namespace serialization {
namespace json {

class Serializer;

enum class Error
{
    Ok,
    ElementNotFound,
    TypeMismatch,
    InvalidIterator,
    Null
};

class Document;

namespace detail {
    class Iterator;
    class Reference;
} // namespace detail

using ExpectedString = coreutil::Expected<std::string, Error>;
using ExpectedInt = coreutil::Expected<int64_t, Error>;
using ExpectedDouble = coreutil::Expected<double, Error>;
using ExpectedBool = coreutil::Expected<bool, Error>;
using ExpectedArray = coreutil::Expected<bool, Error>;
using ExpectedIterator = coreutil::Expected<detail::Iterator, Error>;
using ExpectedConstIterator = coreutil::Expected<const detail::Iterator, Error>;
using ExpectedIteratorPair = coreutil::Expected<std::pair<detail::Iterator, detail::Iterator>, Error>;
using ExpectedConstIteratorPair = coreutil::Expected<std::pair<const detail::Iterator, const detail::Iterator>, Error>;
using ExpectedReference = coreutil::Expected<detail::Reference, Error>;

namespace detail {

class Iterator
{
    using it_t = nlohmann::json::iterator;
    using cit_t = nlohmann::json::const_iterator;

    public:
    using iterator_category = std::forward_iterator_tag;
    using difference_type   = std::ptrdiff_t;
    using value_type        = Reference;
    using reference         = Reference;

    enum class Type
    {
        Array,
        Object,
        None
    };

    Iterator(it_t it, Type t, bool valid);
    Iterator& operator++();
    reference operator*();
    bool operator==(const Iterator& other) const;
    bool operator!=(const Iterator& other) const;

    private:
    friend Reference;
    friend Serializer;
    it_t it_;
    Type type_;
    bool valid_;
};

class Reference
{
    friend Document;

    public:

    detail::Iterator::Type iterable_type() const;
    ExpectedString key() const;

    ExpectedString as_string();
    ExpectedInt as_int();
    ExpectedDouble as_float();
    ExpectedBool as_bool();

    ExpectedIteratorPair array_its();
    // ExpectedConstIteratorPair array_cits();
    ExpectedIteratorPair object_its();
    // ExpectedConstIteratorPair object_cits();

    ExpectedIterator get_key(const std::string& key);

    template<
        typename T, 
        typename = typename std::enable_if<
            std::is_same<typename std::remove_reference<T>::type, std::string>::value
            || std::is_same<typename std::remove_reference<T>::type, int64_t>::value
            || std::is_same<typename std::remove_reference<T>::type, bool>::value
            || std::is_same<typename std::remove_reference<T>::type, double>::value
        >
    >
    coreutil::Expected<T, Error> get_key_as(const std::string& key);
    //ExpectedConstIterator get_key(const std::string& key) const;

    template<typename T, typename = typename std::enable_if<std::is_constructible<nlohmann::json, T>::value>::type>
    void set(T arg)
    {
        (void) arg;
        auto& native_it{it_.it_};
        *native_it = std::forward<T>(arg);
    }

    void set(Reference&& r) { *it_.it_ = std::move(*r.it_.it_); }
    void push_back(Reference&& r){ it_.it_->push_back(std::move(*r.it_.it_)); }


    detail::Iterator add_key(const std::string& key);
    detail::Iterator push_back();

    private:
    friend Iterator;
    friend Serializer;
    detail::Iterator it_;
    explicit Reference(detail::Iterator it);
};

} // namespace detail

class Document
{
    public:
    explicit Document();
    explicit Document(nlohmann::json doc);
    ~Document() = default;
    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;
    Document(Document&&) noexcept = default;
    Document& operator=(Document&&) noexcept = default;

    static Document empty_array();
    static Document empty_map();
    detail::Reference root();

    private:
    friend Serializer;

    nlohmann::json doc_;
};

class Serializer
{
    public:
    using document_t = Document;
    using reference_t = detail::Reference;
    using iterator_t = detail::Iterator;

    enum class Error
    {
        SerializationError,
        DeserializationError,
        JSONFormattingError,
    };

    template<typename T> using Result = coreutil::Expected<T, Error>;
    using NoResult = coreutil::Unexpected<Error>;

    static document_t make_document();

    template<typename Mapper>
    static Result<std::string> serialize(typename Mapper::mapped_t&& object)
    {
        return Mapper::to_document(std::forward<typename Mapper::mapped_t>(object))
            .and_then([](Document&& d) { return (*d.root().it_.it_).dump(); });
    }

    template<typename Mapper>
    static Result<typename Mapper::return_t> deserialize(const std::string& source)
    {
        auto parsed{nlohmann::json::parse(source, nullptr, false)};
        if (parsed.is_discarded()) {
            return NoResult{Error::JSONFormattingError};
        }

        Document d{parsed};
        return Mapper::from_reference(d.root());
    }
};

} //namespace json
} //namespace serialization
} // namespace foundation
} // namespace splitio

#endif
