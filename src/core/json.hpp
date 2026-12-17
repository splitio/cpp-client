#ifndef SPLIT_CORE_JSON_HPP_
#define SPLIT_CORE_JSON_HPP_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace split::core {

// Objects keep their keys sorted, as serde_json does without `preserve_order`.
using Json = nlohmann::json;

// Python's json.dumps(value) with default arguments.
std::string JsonDumps(const Json& value);

// Field readers with serde's rules: a required field that is missing or null is an error, an
// optional one that is missing or null is nullopt, and a value of the wrong type is an error
// (an integer field rejects 1.5, a string field rejects 1). All throw ParseError.
namespace field {

const Json& Required(const Json& object, const char* name);
// nullptr when missing or null.
const Json* Optional(const Json& object, const char* name);

std::string AsString(const Json& value, const char* name);
std::int64_t AsI64(const Json& value, const char* name);
double AsF64(const Json& value, const char* name);
bool AsBool(const Json& value, const char* name);
void RequireObject(const Json& value, const char* name);
void RequireArray(const Json& value, const char* name);

std::optional<std::string> OptionalString(const Json& object, const char* name);
std::optional<std::int64_t> OptionalI64(const Json& object, const char* name);
std::optional<double> OptionalF64(const Json& object, const char* name);
std::optional<bool> OptionalBool(const Json& object, const char* name);

}  // namespace field

}  // namespace split::core

#endif
