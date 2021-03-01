#include "attributes.hpp"

namespace splitio {
inline namespace SPLITIO_NAMESPACE { // NOLINT(readability-identifier-naming)

// Attribute::Value implicit conversions
Attributes::Value::Value(std::string value)                 : value_(std::move(value))   {}
Attributes::Value::Value(const char* value)                 : value_(std::string(value)) {}
Attributes::Value::Value(std::vector<std::string> value)    : value_(std::move(value))   {}
Attributes::Value::Value(uint8_t value)                     : value_(static_cast<int64_t>(value)) {} // NOLINT(google-explicit-constructor)
Attributes::Value::Value(uint16_t value)                    : value_(static_cast<int64_t>(value)) {} // NOLINT(google-explicit-constructor)
Attributes::Value::Value(uint32_t value)                    : value_(static_cast<int64_t>(value)) {} // NOLINT(google-explicit-constructor)
Attributes::Value::Value(uint64_t value)                    : value_(static_cast<int64_t>(value)) {} // NOLINT(google-explicit-constructor)
Attributes::Value::Value(int8_t value)                      : value_(static_cast<int64_t>(value)) {} // NOLINT(google-explicit-constructor)
Attributes::Value::Value(int16_t value)                     : value_(static_cast<int64_t>(value)) {} // NOLINT(google-explicit-constructor)
Attributes::Value::Value(int32_t value)                     : value_(static_cast<int64_t>(value)) {} // NOLINT(google-explicit-constructor)
Attributes::Value::Value(int64_t value)                     : value_(static_cast<int64_t>(value)) {} // NOLINT(google-explicit-constructor)
Attributes::Value::Value(bool value)                        : value_(value) {}


// Attribute constructor & members
Attributes::Attributes(std::initializer_list<map_value> attr_pairs) : map_(attr_pairs) {}

void Attributes::put(const std::string& name, Value&& value)
{
    Attributes::map_type::iterator it;
    bool inserted;
    std::tie(it, inserted) = map_.insert({name, value});
    if (!inserted) { // Element already exists, overwrite
        it->second = value;
    }
}

/*  TODO: Lookup in C++11 stardad if move insertion is really supported
void Attributes::put(std::string&& name, Value&& value)
{
    Attributes::map_type::iterator it;
    bool inserted;
    std::tie(it, inserted) = map_.insert({std::move(name), std::move(value)});
    if (!inserted) { // Element already exists, overwrite
        it->second = std::move(value);
    }
}
*/

template <typename T>
const T* Attributes::get(const std::string& name) const
{
    const auto it = map_.find(name);
    if (it == map_.cend()) {
        return nullptr;
    }
    return splitio::util::backports::any_cast<T>(&(it->second.value_));
}

bool Attributes::remove(const std::string& name)
{
    return map_.erase(name) == 1;
}

template const std::string* Attributes::get(const std::string& name) const;
template const int64_t* Attributes::get(const std::string& name) const;
template const bool* Attributes::get(const std::string& name) const;
template const std::vector<std::string>* Attributes::get(const std::string& name) const;

} // namespace SPLITIO_NAMESPACE
} // namespace splitio
