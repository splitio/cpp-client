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

/// \brief  Iterator class used to traverse the whole json structure.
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

/// \brief Wraps an iterator, and provides type-safe functions to get/update it's value
class Reference
{
    friend Document;

    public:

    /// \brief Get the type of iterable object (if any).
    ///
    /// References can point to objects from an array, an object, or none of the above. This method returns
    /// such information
    ///
    /// \return Type of iterable (or None)
    detail::Iterator::Type iterable_type() const;

    /// \brief  If we're iterating an object, this method allows us to fetch the Key of the current object.
    ///
    /// \return Key if it's anobject, error otherwise
    ExpectedString key() const;

    /// \brief  Try to interpret the current object as a string
    ///
    /// \return String or error
    ExpectedString as_string();

    /// \brief  Try to interpret the current object as an int
    ///
    /// \return int or error
    ExpectedInt as_int();

    /// \brief  Try to interpret the current object as a float
    ///
    /// \return double or error
    ExpectedDouble as_float();

    /// \brief  Try to interpret as boolean
    ///
    /// \return bool or error
    ExpectedBool as_bool();

    /// \brief  Try to parse the current object as an array and return a pair of iterators
    ///
    /// \return Pair of array iterators or error
    ExpectedIteratorPair array_its();

    /// \brief  Try to parse the current object as an object and return a pair of iterators
    ///
    /// \return Pair of object iterators or error
    ExpectedIteratorPair object_its();

    // ExpectedConstIteratorPair array_cits();
    // ExpectedConstIteratorPair object_cits();

    /// \brief  (If this an object) get the nested object with the requested key
    ///
    /// \param key  key associated to the object to be fetched
    ///
    /// \return     Object or error
    ExpectedIterator get_key(const std::string& key);

    //ExpectedConstIterator get_key(const std::string& key) const;

    /// \brief  (If this an object) get the nested object with the requested key
    ///
    /// This method (while being a tamplate) is only implemented for the following types:
    /// - std::string
    /// - bool
    /// - int64_t
    /// - double
    ///
    /// \tparam T   Type that will be used to try and reinterpret the parsed data
    /// \param key  Key to fetch
    ///
    /// \return T if the object's type matches the provided one, an error otherwise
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

    /// \brief  Set the object being pointed to to the provided value
    ///
    /// This is only enabled for certain types, those that can be used to construct a Value
    /// according to the underlying lib. 
    ///
    /// TODO(mredolatti): Eventually we should restrict to only certain types so that we don't
    /// rely on the json library to do this for us.
    ///
    /// \tparam T   Type of object provided
    /// \param arg  Value to store
    template<typename T, typename = typename std::enable_if<std::is_constructible<nlohmann::json, T>::value>::type>
    void set(T arg)
    {
        (void) arg;
        const auto& native_it{it_.it_};
        *native_it = std::forward<T>(arg);
    }

    /// \brief  Set the current object to the value of another reference
    ///
    /// note: The other reference is moved from.
    ///
    /// \param  r   Reference to steal the value from
    void set(Reference&& r) { *it_.it_ = std::move(*r.it_.it_); }

    /// \brief  (Only for arrays) add a Reference to the array
    ///
    /// note: The other reference is moved from.
    ///
    /// \param  r   Reference to steal thev alue from
    void push_back(Reference&& r){ it_.it_->push_back(std::move(*r.it_.it_)); }

    /// \brief  (Only for objects) Add a new key to the object and initialize it to nullptr
    ///
    /// \param  key to add
    ///
    /// \return An iterator to the newly created key
    detail::Iterator add_key(const std::string& key);

    /// \brief  (Only for arrays) add a new element and set it to nullptr
    ///
    /// \return An iterator to the newly pushed element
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
    /// \brief Default constructor
    explicit Document();

    /// \brief  Construct a document from a json value
    ///
    /// \param  doc library json value
    explicit Document(nlohmann::json doc);


    /// \name   Special functions
    /// \{
    ~Document() = default;
    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;
    Document(Document&&) noexcept = default;
    Document& operator=(Document&&) noexcept = default;
    /// \}

    /// \brief  Create a document starting with an empty array
    ///
    /// \return New document
    static Document empty_array();

    /// \brief  Create a document starting with an empty object
    ///
    /// \return New document
    static Document empty_map();

    /// \brief  Get a reference to the root object of the document
    ///
    /// \return Reference to the root object/value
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

    /// \brief  Create a new document
    ///
    /// \return New document
    static document_t make_document();

    /// \brief  Serialize a document into a string
    ///
    /// \tparam Mapper  Mapper used to turn the object into a document
    /// \param  object  Object to serialize
    ///
    /// \return serialized object (string) or error
    template<typename Mapper>
    static Result<std::string> serialize(typename Mapper::mapped_t&& object)
    {
        return Mapper::to_document(std::forward<typename Mapper::mapped_t>(object))
            .and_then([](Document&& d) { return (*d.root().it_.it_).dump(); });
    }

    /// \brief  Deserialize an value (from string to object)
    ///
    /// \tparam Mapper  Mapper used to turn the document into an object
    /// \param source   source string to parse
    ///
    /// \return Constructed object or error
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
