#include <splitio/foundation/serialization/json.hpp>

#include <splitio/foundation/coreutil/expected.hpp>
#include <splitio/foundation/backports/memory.hpp>

namespace splitio {
namespace foundation {
namespace serialization {
namespace json {

Document::Document(nlohmann::json doc) :
    doc_{std::move(doc)}
{}

// Modifiers

void Document::add_string(const std::string& key, std::string value) { doc_[key] = std::move(value); }
void Document::add_int(const std::string& key, int64_t value) { doc_[key] = value; }
void Document::add_bool(const std::string& key, bool value) { doc_[key] = value; }
void Document::add_float(const std::string &key, double value) { doc_[key] = value; }
void Document::add_null(const std::string& key) { doc_[key] = nullptr; }
void Document::add_document(const std::string& key, Document value) { doc_[key] = std::move(value.doc_); }

Error Document::add_to_array(const std::string& key, int64_t value)
{
    auto it{doc_.find(key)};
    if (it == doc_.end()) {
        doc_[key] = nlohmann::json::array({value});
        return Error::Ok;
    }

    if (!it->is_array()) {
        return Error::TypeMismatch;
    }

    it->push_back(value);
    return Error::Ok;
}

Error Document::add_to_array(const std::string& key, std::string value)
{
    auto it{doc_.find(key)};
    if (it == doc_.end()) {
        doc_[key] = nlohmann::json::array({std::move(value)});
        return Error::Ok;
    }

    if (!it->is_array()) {
        return Error::TypeMismatch;
    }

    it->push_back(std::move(value));
    return Error::Ok;
}

Error Document::add_to_array(const std::string& key, Document value)
{
    auto it{doc_.find(key)};
    if (it == doc_.end()) {
        doc_[key] = nlohmann::json::array({value.doc_});
        return Error::Ok;
    }

    if (!it->is_array()) {
        return Error::TypeMismatch;
    }

    it->push_back(std::move(value.doc_));
    return Error::Ok;
}

Error Document::add_to_array(const std::string& key, bool value)
{
    auto it{doc_.find(key)};
    if (it == doc_.end()) {
        doc_[key] = nlohmann::json::array({value});
        return Error::Ok;
    }

    if (!it->is_array()) {
        return Error::TypeMismatch;
    }

    it->push_back(value);
    return Error::Ok;

}

Error Document::add_to_array(const std::string& key, double value)
{
    auto it{doc_.find(key)};
    if (it == doc_.end()) {
        doc_[key] = nlohmann::json::array({value});
        return Error::Ok;
    }

    if (!it->is_array()) {
        return Error::TypeMismatch;
    }

    it->push_back(value);
    return Error::Ok;
}

Error Document::add_null_to_array(const std::string& key)
{
    auto it{doc_.find(key)};
    if (it == doc_.end()) {
        doc_[key] = nlohmann::json::array({nullptr});
        return Error::Ok;
    }

    if (!it->is_array()) {
        return Error::TypeMismatch;
    }

    it->push_back(nullptr);
    return Error::Ok;
}

// -- Accessors

Document::ExpectedString Document::get_string(const std::string& key) const
{
    auto it{doc_.find(key)};
    if (it == doc_.end()) {
        return coreutil::Unexpected<Error>{Error::ElementNotFound};
    }

    if (!it->is_string()) {
        return coreutil::Unexpected<Error>{Error::TypeMismatch};
    }
    return it->get<nlohmann::json::string_t>();
}

Document::ExpectedInt Document::get_int(const std::string& key) const
{
    auto it{doc_.find(key)};
    if (it == doc_.end()) {
        return coreutil::Unexpected<Error>{Error::ElementNotFound};
    }

    if (!it->is_number_integer()) {
        return coreutil::Unexpected<Error>{Error::TypeMismatch};
    }
    return it->get<nlohmann::json::number_integer_t>();
}

Document::ExpectedDocument Document::get_document(const std::string& key) const
{
    auto it{doc_.find(key)};
    if (it == doc_.end()) {
        return coreutil::Unexpected<Error>{Error::ElementNotFound};
    }

    if (!it->is_object()) {
        return coreutil::Unexpected<Error>{Error::TypeMismatch};
    }
    return Document::ExpectedDocument{Document{it->get<nlohmann::json::object_t>()}};
}


Document::ExpectedDouble Document::get_float(const std::string& key) const
{
    auto it{doc_.find(key)};
    if (it == doc_.end()) {
        return coreutil::Unexpected<Error>{Error::ElementNotFound};
    }

    if (!it->is_number_float()) {
        return coreutil::Unexpected<Error>{Error::TypeMismatch};
    }
    return it->get<nlohmann::json::number_float_t>();
}

Document::ExpectedBool Document::get_bool(const std::string& key) const
{
    auto it{doc_.find(key)};
    if (it == doc_.end()) {
        return coreutil::Unexpected<Error>{Error::ElementNotFound};
    }

    if (!it->is_boolean()) {
        return coreutil::Unexpected<Error>{Error::TypeMismatch};
    }
    return it->get<nlohmann::json::boolean_t>();

}

// Array iterator

Document::ExpectedIterator Document::begin(const std::string& key) const
{
    auto it{doc_.find(key)};
    if (it == doc_.end()) {
        return coreutil::Unexpected<Error>{Error::ElementNotFound};
    }

    if (it->is_array()) return Iterator{it->begin(), Document::Iterator::Type::Array};
    if (it->is_object()) return Iterator{it->begin(), Document::Iterator::Type::Object};
    return coreutil::Unexpected<Error>{Error::TypeMismatch};
}

Document::ExpectedIterator Document::end(const std::string& key) const
{
    auto it{doc_.find(key)};
    if (it == doc_.end()) {
        return coreutil::Unexpected<Error>{Error::ElementNotFound};
    }

    if (it->is_array()) return Iterator{it->end(), Document::Iterator::Type::Array};
    if (it->is_object()) return Iterator{it->end(), Document::Iterator::Type::Object};
    return coreutil::Unexpected<Error>{Error::TypeMismatch};
}

// Private

const nlohmann::json& Document::internal() const
{
    return doc_;
}

// Document::Iterator

Document::Iterator& Document::Iterator::operator++()
{
    ++view_.it_;
    return *this;
}

Document::Iterator::reference Document::Iterator::operator*()
{
    return view_;
}

Document::Iterator::pointer Document::Iterator::operator->()
{
    return &view_;
}

bool Document::Iterator::operator==(const Document::Iterator& other) const
{
    return view_.it_ == other.view_.it_;
}

bool Document::Iterator::operator!=(const Document::Iterator& other) const
{
    return !(view_.it_ == other.view_.it_);
}

Document::Iterator::Iterator(Iterator::it_t it, Document::Iterator::Type type) :
    view_{std::move(it), type}
{}

// Document::Iterator::View

Document::Iterator::View::View(it_t it, Document::Iterator::Type type) :
    it_{std::move(it)},
    type_{type}
{}

Document::Iterator::Type Document::Iterator::View::iterable_type() const
{
    return type_;
}

Document::ExpectedString Document::Iterator::View::key() const
{
    return type_ == Document::Iterator::Type::Object ?
        ExpectedString{it_.key()} :
        coreutil::Unexpected<Error>{Error::TypeMismatch};
}

Document::ExpectedString Document::Iterator::View::as_string() const 
{
    if (!it_->is_string()) {
        return coreutil::Unexpected<Error>{Error::TypeMismatch};
    }
    return it_->get<nlohmann::json::string_t>();
}

Document::ExpectedInt Document::Iterator::View::as_int() const
{
    if (!it_->is_number_integer()) {
        return coreutil::Unexpected<Error>{Error::TypeMismatch};
    }
    return it_->get<nlohmann::json::number_integer_t>();
}

Document::ExpectedDocument Document::Iterator::View::as_document() const
{
    if (!it_->is_object()) {
        return coreutil::Unexpected<Error>{Error::TypeMismatch};
    }
    return ExpectedDocument{Document{*it_}};
}

Document::ExpectedDouble Document::Iterator::View::as_float() const
{
    if (!it_->is_number_float()) {
        return coreutil::Unexpected<Error>{Error::TypeMismatch};
    }
    return it_->get<nlohmann::json::number_float_t>();
}

Document::ExpectedBool Document::Iterator::View::as_bool() const
{
    if (!it_->is_boolean()) {
        return coreutil::Unexpected<Error>{Error::TypeMismatch};
    }
    return it_->get<nlohmann::json::boolean_t>();
}

// -- SERIALIZER

Serializer::document_t Serializer::make_document()
{
    return Serializer::document_t{};
}

} //namespace json
} //namespace serialization
} // namespace foundation
} // namespace splitio
