#include "core/json.hpp"

#include <cstdio>
#include <limits>

#include "core/error.hpp"
#include "core/pycompat.hpp"
#include "core/unicode.hpp"

namespace split::core {

namespace {

void DumpStr(std::string& out, std::string_view s) {
    out.push_back('"');
    std::size_t i = 0;
    while (i < s.size()) {
        const char32_t c = NextCodePoint(s, i);
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case 0x08: out += "\\b"; break;
            case 0x0C: out += "\\f"; break;
            default:
                if (c >= 0x20 && c <= 0x7E) {
                    out.push_back(static_cast<char>(c));
                } else {
                    char buf[16];
                    auto unit = [&](unsigned u) {
                        std::snprintf(buf, sizeof(buf), "\\u%04x", u);
                        out += buf;
                    };
                    if (c >= 0x10000) {
                        const char32_t v = c - 0x10000;
                        unit(0xD800 + static_cast<unsigned>(v >> 10));
                        unit(0xDC00 + static_cast<unsigned>(v & 0x3FF));
                    } else {
                        unit(static_cast<unsigned>(c));
                    }
                }
        }
    }
    out.push_back('"');
}

void DumpInto(std::string& out, const Json& value) {
    switch (value.type()) {
        case Json::value_t::null: out += "null"; break;
        case Json::value_t::boolean: out += value.get<bool>() ? "true" : "false"; break;
        case Json::value_t::number_float: out += FloatRepr(value.get<double>()); break;
        case Json::value_t::number_integer: out += std::to_string(value.get<std::int64_t>()); break;
        case Json::value_t::number_unsigned: out += std::to_string(value.get<std::uint64_t>()); break;
        case Json::value_t::string: DumpStr(out, value.get_ref<const std::string&>()); break;
        case Json::value_t::array: {
            out.push_back('[');
            bool first = true;
            for (const auto& item : value) {
                if (!first) out += ", ";
                first = false;
                DumpInto(out, item);
            }
            out.push_back(']');
            break;
        }
        case Json::value_t::object: {
            out.push_back('{');
            bool first = true;
            for (auto it = value.begin(); it != value.end(); ++it) {
                if (!first) out += ", ";
                first = false;
                DumpStr(out, it.key());
                out += ": ";
                DumpInto(out, it.value());
            }
            out.push_back('}');
            break;
        }
        default: out += "null"; break;
    }
}

[[noreturn]] void TypeError(const char* name, const char* want) {
    throw ParseError(std::string("invalid type for ") + name + ": expected " + want);
}

}  // namespace

std::string JsonDumps(const Json& value) {
    std::string out;
    DumpInto(out, value);
    return out;
}

namespace field {

const Json& Required(const Json& object, const char* name) {
    const Json* v = Optional(object, name);
    if (v == nullptr) {
        throw ParseError(std::string("missing field ") + name);
    }
    return *v;
}

const Json* Optional(const Json& object, const char* name) {
    if (!object.is_object()) {
        TypeError(name, "a field of an object");
    }
    const auto it = object.find(name);
    if (it == object.end() || it->is_null()) {
        return nullptr;
    }
    return &*it;
}

std::string AsString(const Json& value, const char* name) {
    if (!value.is_string()) TypeError(name, "a string");
    return value.get<std::string>();
}

std::int64_t AsI64(const Json& value, const char* name) {
    if (value.is_number_integer() && !value.is_number_unsigned()) return value.get<std::int64_t>();
    if (value.is_number_unsigned()) {
        const auto u = value.get<std::uint64_t>();
        if (u <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
            return static_cast<std::int64_t>(u);
        }
    }
    TypeError(name, "an i64");
}

double AsF64(const Json& value, const char* name) {
    if (!value.is_number()) TypeError(name, "a number");
    return value.get<double>();
}

bool AsBool(const Json& value, const char* name) {
    if (!value.is_boolean()) TypeError(name, "a boolean");
    return value.get<bool>();
}

void RequireObject(const Json& value, const char* name) {
    if (!value.is_object()) TypeError(name, "an object");
}

void RequireArray(const Json& value, const char* name) {
    if (!value.is_array()) TypeError(name, "an array");
}

std::optional<std::string> OptionalString(const Json& object, const char* name) {
    const Json* v = Optional(object, name);
    return v ? std::optional<std::string>(AsString(*v, name)) : std::nullopt;
}

std::optional<std::int64_t> OptionalI64(const Json& object, const char* name) {
    const Json* v = Optional(object, name);
    return v ? std::optional<std::int64_t>(AsI64(*v, name)) : std::nullopt;
}

std::optional<double> OptionalF64(const Json& object, const char* name) {
    const Json* v = Optional(object, name);
    return v ? std::optional<double>(AsF64(*v, name)) : std::nullopt;
}

std::optional<bool> OptionalBool(const Json& object, const char* name) {
    const Json* v = Optional(object, name);
    return v ? std::optional<bool>(AsBool(*v, name)) : std::nullopt;
}

}  // namespace field

}  // namespace split::core
