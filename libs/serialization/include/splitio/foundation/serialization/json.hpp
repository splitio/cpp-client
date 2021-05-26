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
    Null
};

class Document
{
    public:

    using ExpectedString = coreutil::Expected<std::string, Error>;
    using ExpectedInt = coreutil::Expected<int64_t, Error>;
    using ExpectedDocument = coreutil::Expected<Document, Error>;
    using ExpectedDouble = coreutil::Expected<double, Error>;
    using ExpectedBool = coreutil::Expected<bool, Error>;

    class ArrayIterator
    {
        private:
        using it_t = nlohmann::json::const_iterator; //array_t::iterator;

        public:

        class View
        {
            public:
            ExpectedString as_string() const;
            ExpectedInt as_int() const;
            ExpectedDocument as_document() const;
            ExpectedDouble as_float() const;
            ExpectedBool as_bool() const;

            private:
            friend ArrayIterator;
            explicit View(it_t it);
            it_t it_;
        };
        
        using iterator_category = std::forward_iterator_tag;
        using difference_type   = std::ptrdiff_t;
        using value_type        = View;
        using pointer           = View*;
        using reference         = View&;

        explicit ArrayIterator(it_t it);
        ArrayIterator& operator++();
        pointer operator->();
        reference operator*();
        bool operator==(const ArrayIterator& other) const;
        bool operator!=(const ArrayIterator& other) const;

        private:
        View view_;
    };

    using ExpectedArrayIterator = coreutil::Expected<ArrayIterator, Error>;

    explicit Document() = default;
    ~Document() = default;
    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;
    Document(Document&&) noexcept = default;
    Document& operator=(Document&&) noexcept = default;

    void add_string(const std::string& key, std::string value);
    void add_int(const std::string& key, int64_t value);
    void add_bool(const std::string& key, bool value);
    void add_float(const std::string &key, double value);
    void add_null(const std::string& key);
    void add_document(const std::string& key, Document value);

    Error add_to_array(const std::string& key, std::string value);
    Error add_to_array(const std::string& key, int64_t value);
    Error add_to_array(const std::string& key, bool value);
    Error add_to_array(const std::string& key, double value);
    Error add_null_to_array(const std::string& key);
    Error add_to_array(const std::string& key, Document value);

    ExpectedString get_string(const std::string& key) const;
    ExpectedInt get_int(const std::string& key) const;
    ExpectedDocument get_document(const std::string& key) const;
    ExpectedDouble get_float(const std::string& key) const;
    ExpectedBool get_bool(const std::string& key) const;

    ExpectedArrayIterator begin(const std::string& key) const;
    ExpectedArrayIterator end(const std::string& key) const;

    private:
    friend Serializer;
    const nlohmann::json& internal() const;
    explicit Document(nlohmann::json doc);
    nlohmann::json doc_;
};

class Serializer
{
    public:
    using document_t = Document;

    static document_t make_document();

    template<typename T>
    static std::string serialize(T&& object)
    {
        return  object.template to_document<Serializer>().internal().dump();
    }

    template<typename T>
    static T deserialize(const std::string& source)
    {
        return std::remove_reference<T>::type::template from_document<Serializer>(document_t{nlohmann::json::parse(source)});
    }
};

} //namespace json
} //namespace serialization
} // namespace foundation
} // namespace splitio

#endif
