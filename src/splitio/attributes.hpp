#ifndef SPLITIO_ATTRIBUTES_HPP
#define SPLITIO_ATTRIBUTES_HPP

#include "splitio/util/backports/any.hpp"
#include "splitio/util/config.hpp"

#include <initializer_list>
#include <cstdint>
#include <string>
#include <vector>
#include <unordered_map>

namespace splitio {
inline namespace SPLITIO_NAMESPACE { // NOLINT(readability-identifier-naming)

/// \brief  Attributes-storage class
class Attributes
{
    private:

    /// \brief  Wrapper for `any` objects with implicit conversion operators for supported attribute types
    class Value
    {
        public:
                
        /// \brief  Default special members
        /// \{
        Value() = default;
        Value(const Value&) = default;
        Value(Value&&) = default;
        Value& operator=(const Value&) = default;
        Value& operator=(Value&&) = default;
        ~Value() = default;
        /// \}

        /// \brief  Overload set for implicit conversions (constructors) for each supported type
        /// \{
        Value(std::string value);                // NOLINT(google-explicit-constructor)
        Value(const char* value);                       // NOLINT(google-explicit-constructor)
        Value(std::vector<std::string> value);   // NOLINT(google-explicit-constructor)
        Value(uint8_t value);                           // NOLINT(google-explicit-constructor)
        Value(uint16_t value);                           // NOLINT(google-explicit-constructor)
        Value(uint32_t value);                           // NOLINT(google-explicit-constructor)
        Value(uint64_t value);                           // NOLINT(google-explicit-constructor)
        Value(int8_t value);                           // NOLINT(google-explicit-constructor)
        Value(int16_t value);                           // NOLINT(google-explicit-constructor)
        Value(int32_t value);                           // NOLINT(google-explicit-constructor)
        Value(int64_t value);                           // NOLINT(google-explicit-constructor)
        Value(bool value);                              // NOLINT(google-explicit-constructor)
        /// \}

        private:
        friend Attributes;
        splitio::util::backports::any value_;
    };

    using map_type = std::unordered_map<std::string, Value>;
    using map_value = map_type::value_type;

    public:
    Attributes(std::initializer_list<map_value> attr_pairs);
    Attributes() = default;
    Attributes(const Attributes&) = default;
    Attributes(Attributes&&) = default;
    Attributes& operator=(const Attributes&) = default;
    Attributes& operator=(Attributes&&) = default;
    
    void put(const std::string& name, Value&& value);
//    void put(std::string&& name, Value&& value); // TODO: See .cpp for explanation on why this is commented right now.

    template <typename T>
    const T* get(const std::string& name) const;

    bool remove(const std::string& name);
        
    private:
    map_type map_;
};

}  // namespace SPLITIO_NAMESPACE  // NOLINT(google-readability-namespace-comments) -- clang-tidy doesn't detect macro expansion
}  // namespace splitio

#endif
