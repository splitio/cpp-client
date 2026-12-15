#include "core/input.hpp"

#include <cmath>
#include <cstdio>
#include <utility>

#include "core/pycompat.hpp"
#include "core/unicode.hpp"

namespace split::core {

namespace {

// Python's repr(str): single quotes unless the text has a single quote and no double quote.
std::string ReprStr(std::string_view text) {
    const char quote =
        (text.find('\'') != std::string_view::npos && text.find('"') == std::string_view::npos) ? '"' : '\'';
    std::string out(1, quote);
    std::size_t i = 0;
    while (i < text.size()) {
        const char32_t c = NextCodePoint(text, i);
        if (c == U'\\') {
            out += "\\\\";
        } else if (c == U'\n') {
            out += "\\n";
        } else if (c == U'\r') {
            out += "\\r";
        } else if (c == U'\t') {
            out += "\\t";
        } else if (c == static_cast<char32_t>(quote)) {
            out += '\\';
            out += quote;
        } else if (c < 0x20 || (c >= 0x7f && c <= 0xa0)) {
            char buf[8];
            std::snprintf(buf, sizeof buf, "\\x%02x", static_cast<unsigned>(c));
            out += buf;
        } else {
            AppendUtf8(out, c);
        }
    }
    out += quote;
    return out;
}

}  // namespace

Input Input::Null() { return Input(); }

Input Input::boolean(bool value) {
    Input out;
    out.kind_ = InputKind::kBool;
    out.boolean_ = value;
    return out;
}

Input Input::Integer(const Int128& value) {
    Input out;
    out.kind_ = InputKind::kInt;
    out.integer_ = value;
    return out;
}

Input Input::Floating(double value) {
    Input out;
    out.kind_ = InputKind::kFloat;
    out.floating_ = value;
    return out;
}

Input Input::string(std::string value) {
    Input out;
    out.kind_ = InputKind::kStr;
    out.text_ = std::move(value);
    return out;
}

Input Input::List(std::vector<Input> items) {
    Input out;
    out.kind_ = InputKind::kList;
    out.items_ = std::move(items);
    return out;
}

Input Input::Map(std::vector<std::string> keys, std::vector<Input> values) {
    Input out;
    out.kind_ = InputKind::kMap;
    out.keys_ = std::move(keys);
    out.items_ = std::move(values);
    return out;
}

Input Input::key(Input matching, Input bucketing) {
    Input out;
    out.kind_ = InputKind::kKey;
    out.matching_ = std::make_shared<const Input>(std::move(matching));
    out.bucketing_ = std::make_shared<const Input>(std::move(bucketing));
    return out;
}

Input Input::Object() {
    Input out;
    out.kind_ = InputKind::kObject;
    return out;
}

Input Input::FromJson(const Json& value) {
    if (value.is_null()) {
        return Null();
    }
    if (value.is_boolean()) {
        return boolean(value.get<bool>());
    }
    if (value.is_number_integer()) {
        if (value.is_number_unsigned()) {
            return Integer(Int128::FromU64(value.get<std::uint64_t>()));
        }
        return Integer(Int128::FromI64(value.get<std::int64_t>()));
    }
    if (value.is_number_float()) {
        return Floating(value.get<double>());
    }
    if (value.is_string()) {
        return string(value.get<std::string>());
    }
    if (value.is_array()) {
        std::vector<Input> items;
        items.reserve(value.size());
        for (const auto& item : value) {
            items.push_back(FromJson(item));
        }
        return List(std::move(items));
    }
    std::vector<std::string> keys;
    std::vector<Input> values;
    for (const auto& entry : value.items()) {
        keys.push_back(entry.key());
        values.push_back(FromJson(entry.value()));
    }
    return Map(std::move(keys), std::move(values));
}

std::optional<std::string_view> Input::AsStr() const noexcept {
    if (kind_ != InputKind::kStr) {
        return std::nullopt;
    }
    return std::string_view(text_);
}

bool Input::IsPyNumber() const noexcept {
    return kind_ == InputKind::kBool || kind_ == InputKind::kInt || kind_ == InputKind::kFloat;
}

Json Input::ToJson() const {
    switch (kind_) {
        case InputKind::kNull:
        case InputKind::kKey:
        case InputKind::kObject: return Json(nullptr);
        case InputKind::kBool: return Json(boolean_);
        case InputKind::kInt:
        case InputKind::kFloat: {
            const std::optional<Json> number = AsNumber();
            return number ? *number : Json(nullptr);
        }
        case InputKind::kStr: return Json(text_);
        case InputKind::kList: {
            Json array = Json::array();
            for (const Input& item : items_) {
                array.push_back(item.ToJson());
            }
            return array;
        }
        case InputKind::kMap: {
            Json object = Json::object();
            for (std::size_t i = 0; i < keys_.size(); ++i) {
                object[keys_[i]] = items_[i].ToJson();
            }
            return object;
        }
    }
    return Json(nullptr);
}

Json Input::ToEvaluationJson() const {
    if (kind_ != InputKind::kMap) return ToJson();
    Json object = Json::object();
    for (std::size_t i = 0; i < keys_.size(); ++i) {
        const Input& item = items_[i];
        object[keys_[i]] =
            item.kind_ == InputKind::kFloat && !std::isfinite(item.floating_) ? Json(item.floating_) : item.ToJson();
    }
    return object;
}

std::optional<Json> Input::AsNumber() const {
    if (kind_ == InputKind::kInt) {
        if (const auto i = integer_.ToI64()) {
            return Json(*i);
        }
        if (const auto u = integer_.ToU64()) {
            return Json(*u);
        }
        return Json(integer_.ToDouble());
    }
    if (kind_ == InputKind::kFloat && std::isfinite(floating_)) {
        return Json(floating_);
    }
    return std::nullopt;
}

std::string Input::PyStr() const {
    if (kind_ == InputKind::kStr) {
        return text_;
    }
    return PyRepr();
}

std::string Input::PyRepr() const {
    switch (kind_) {
        case InputKind::kNull: return "None";
        case InputKind::kBool: return boolean_ ? "True" : "False";
        case InputKind::kInt: return integer_.ToDecimal();
        case InputKind::kFloat:
            if (std::isnan(floating_)) {
                return "nan";
            }
            if (std::isinf(floating_)) {
                return floating_ > 0 ? "inf" : "-inf";
            }
            return FloatRepr(floating_);
        case InputKind::kStr: return ReprStr(text_);
        case InputKind::kList: {
            std::string out = "[";
            for (std::size_t i = 0; i < items_.size(); ++i) {
                out += (i == 0 ? "" : ", ");
                out += items_[i].PyRepr();
            }
            return out + "]";
        }
        case InputKind::kMap: {
            std::string out = "{";
            for (std::size_t i = 0; i < keys_.size(); ++i) {
                out += (i == 0 ? "" : ", ");
                out += ReprStr(keys_[i]) + ": " + items_[i].PyRepr();
            }
            return out + "}";
        }
        case InputKind::kKey: return "<splitio.client.key.Key object>";
        case InputKind::kObject: return "<object object>";
    }
    return "None";
}

}  // namespace split::core
