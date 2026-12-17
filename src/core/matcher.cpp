#include "core/matcher.hpp"

#include <algorithm>
#include <cmath>

#include "core/error.hpp"
#include "core/pycompat.hpp"
#include "core/unicode.hpp"

namespace split::core {

namespace {

std::vector<std::string> Strings(const Json& items) {
    std::vector<std::string> out;
    for (const auto& v : items) {
        if (v.is_string()) {
            out.push_back(v.get<std::string>());
        }
    }
    return out;
}

StringSet ToStringSet(const Json& items) {
    auto list = Strings(items);
    return StringSet(std::make_move_iterator(list.begin()), std::make_move_iterator(list.end()));
}

DataType ParseDataType(const std::string& raw) {
    if (raw == "NUMBER") return DataType::kNumber;
    if (raw == "DATETIME") return DataType::kDatetime;
    throw ParseError("invalid dataType " + raw);
}

Number ParseNumber(const Json& n, DataType dt, AttributeRules rules) {
    // The browser rules compare doubles in the rule's own unit, so a date stays in milliseconds.
    if (rules == AttributeRules::kBrowser) return n.get<double>();
    if (dt == DataType::kNumber) {
        if (n.is_number_unsigned()) return Int128::FromU64(n.get<std::uint64_t>());
        if (n.is_number_integer()) return Int128::FromI64(n.get<std::int64_t>());
        return n.get<double>();
    }
    if (n.is_number_unsigned()) return static_cast<double>(n.get<std::uint64_t>()) / 1000.0;
    if (n.is_number_integer()) return static_cast<double>(n.get<std::int64_t>()) / 1000.0;
    return n.get<double>() / 1000.0;
}

ParseError Missing(const std::string& type, const char* f) { return ParseError(type + " matcher requires " + f); }

const Json& MatcherData(const Json& raw, const std::string& type, const char* f) {
    const Json* d = field::Optional(raw, f);
    if (d == nullptr) throw Missing(type, f);
    return *d;
}

}  // namespace

std::optional<Matcher> CompileMatcher(const Json& raw, AttributeRules rules) {
    const std::string t = field::AsString(field::Required(raw, "matcherType"), "matcherType");
    Matcher m;
    m.negate = field::AsBool(field::Required(raw, "negate"), "negate");
    if (const Json* ks = field::Optional(raw, "keySelector")) {
        m.attribute = field::OptionalString(*ks, "attribute");
    }
    auto whitelist = [&]() -> const Json& { return MatcherData(raw, t, "whitelistMatcherData").at("whitelist"); };
    auto string_data = [&]() { return MatcherData(raw, t, "stringMatcherData").get<std::string>(); };
    auto segment = [&]() {
        return MatcherData(raw, t, "userDefinedSegmentMatcherData").at("segmentName").get<std::string>();
    };
    auto unary = [&](NumericOp op) {
        const Json& d = MatcherData(raw, t, "unaryNumericMatcherData");
        const DataType dt = ParseDataType(d.at("dataType").get<std::string>());
        return kind::Numeric{op, dt, ParseNumber(d.at("value"), dt, rules), rules};
    };
    auto semver = [&](SemverOp op) { return kind::Semver{op, Semver::Parse(string_data())}; };

    if (t == "ALL_KEYS")
        m.kind = kind::AllKeys{};
    else if (t == "IN_SEGMENT")
        m.kind = kind::InSegment{segment()};
    else if (t == "IN_LARGE_SEGMENT") {
        // Legacy definitions used the regular-segment field for this unsupported type.
        // Keep them unsupported rather than rejecting unrelated flags in the response.
        if (field::Optional(raw, "userDefinedLargeSegmentMatcherData") == nullptr) return std::nullopt;
        m.kind = kind::InLargeSegment{
            MatcherData(raw, t, "userDefinedLargeSegmentMatcherData").at("largeSegmentName").get<std::string>()};
    } else if (t == "IN_RULE_BASED_SEGMENT")
        m.kind = kind::InRuleBasedSegment{segment()};
    else if (t == "WHITELIST")
        m.kind = kind::Whitelist{ToStringSet(whitelist())};
    else if (t == "EQUAL_TO")
        m.kind = unary(NumericOp::kEqualTo);
    else if (t == "GREATER_THAN_OR_EQUAL_TO")
        m.kind = unary(NumericOp::kGreaterThanOrEqual);
    else if (t == "LESS_THAN_OR_EQUAL_TO")
        m.kind = unary(NumericOp::kLessThanOrEqual);
    else if (t == "BETWEEN") {
        const Json& d = MatcherData(raw, t, "betweenMatcherData");
        const DataType dt = ParseDataType(d.at("dataType").get<std::string>());
        m.kind = kind::Between{dt, ParseNumber(d.at("start"), dt, rules), ParseNumber(d.at("end"), dt, rules), rules};
    } else if (t == "EQUAL_TO_SET")
        m.kind = kind::Set{SetOp::kEqualTo, ToStringSet(whitelist()), rules};
    else if (t == "PART_OF_SET")
        m.kind = kind::Set{SetOp::kPartOf, ToStringSet(whitelist()), rules};
    else if (t == "CONTAINS_ALL_OF_SET")
        m.kind = kind::Set{SetOp::kContainsAll, ToStringSet(whitelist()), rules};
    else if (t == "CONTAINS_ANY_OF_SET")
        m.kind = kind::Set{SetOp::kContainsAny, ToStringSet(whitelist()), rules};
    else if (t == "STARTS_WITH")
        m.kind = kind::String{StringOp::kStartsWith, Strings(whitelist())};
    else if (t == "ENDS_WITH")
        m.kind = kind::String{StringOp::kEndsWith, Strings(whitelist())};
    else if (t == "CONTAINS_STRING")
        m.kind = kind::String{StringOp::kContains, Strings(whitelist())};
    else if (t == "IN_SPLIT_TREATMENT") {
        const Json& d = MatcherData(raw, t, "dependencyMatcherData");
        m.kind = kind::Dependency{d.at("split").get<std::string>(), d.at("treatments").get<std::vector<std::string>>()};
    } else if (t == "EQUAL_TO_BOOLEAN") {
        const Json* b = field::Optional(raw, "booleanMatcherData");
        m.kind = kind::Boolean{b ? *b : Json(), rules};
    } else if (t == "MATCHES_STRING")
        m.kind = kind::Regex{std::make_shared<const CompiledRegex>(string_data())};
    else if (t == "EQUAL_TO_SEMVER")
        m.kind = semver(SemverOp::kEqualTo);
    else if (t == "GREATER_THAN_OR_EQUAL_TO_SEMVER")
        m.kind = semver(SemverOp::kGreaterThanOrEqual);
    else if (t == "LESS_THAN_OR_EQUAL_TO_SEMVER")
        m.kind = semver(SemverOp::kLessThanOrEqual);
    else if (t == "BETWEEN_SEMVER") {
        const Json& d = MatcherData(raw, t, "betweenStringMatcherData");
        m.kind = kind::BetweenSemver{Semver::Parse(d.at("start").get<std::string>()),
                                     Semver::Parse(d.at("end").get<std::string>())};
    } else if (t == "IN_LIST_SEMVER") {
        StringSet versions;
        for (const auto& s : Strings(whitelist())) {
            if (s.empty()) continue;
            if (auto v = Semver::Parse(s)) versions.insert(v->version());
        }
        m.kind = kind::InListSemver{std::move(versions)};
    } else {
        return std::nullopt;
    }
    return m;
}

namespace {

std::string AsString(const MatchValue& input) {
    if (input.attribute == nullptr) return std::string(input.key);
    if (input.attribute->is_string()) return input.attribute->get<std::string>();
    return JsonDumps(*input.attribute);
}

std::optional<Int128> AsInt(const MatchValue& input) {
    if (input.attribute == nullptr) return ParseInt(input.key);
    const Json& v = *input.attribute;
    if (v.is_string()) return ParseInt(v.get_ref<const std::string&>());
    if (v.is_number_unsigned()) return Int128::FromU64(v.get<std::uint64_t>());
    if (v.is_number_integer()) return Int128::FromI64(v.get<std::int64_t>());
    return std::nullopt;
}

StringSet Chars(std::string_view s) {
    StringSet out;
    std::size_t i = 0;
    while (i < s.size()) {
        std::string one;
        AppendUtf8(one, NextCodePoint(s, i));
        out.insert(std::move(one));
    }
    return out;
}

std::optional<std::pair<StringSet, bool>> ServerSet(const MatchValue& input) {
    if (input.attribute == nullptr) return std::make_pair(Chars(input.key), false);
    const Json& value = *input.attribute;
    if (value.is_string()) return std::make_pair(Chars(value.get_ref<const std::string&>()), false);
    if (value.is_object()) {
        StringSet keys;
        for (auto it = value.begin(); it != value.end(); ++it) keys.insert(it.key());
        return std::make_pair(std::move(keys), false);
    }
    if (!value.is_array()) return std::nullopt;
    StringSet set;
    bool other = false;
    for (const auto& item : value) {
        if (item.is_string()) {
            set.insert(item.get<std::string>());
        } else if (item.is_array() || item.is_object()) {
            return std::nullopt;
        } else {
            other = true;
        }
    }
    return std::make_pair(std::move(set), other);
}

std::string DartToString(const Json& value) {
    if (value.is_string()) return value.get<std::string>();
    if (value.is_boolean()) return value.get<bool>() ? "true" : "false";
    if (value.is_null()) return "null";
    if (value.is_array()) {
        std::string out = "[";
        for (std::size_t i = 0; i < value.size(); ++i) {
            if (i != 0) out += ", ";
            out += DartToString(value[i]);
        }
        return out + "]";
    }
    if (value.is_object()) {
        std::string out = "{";
        std::size_t i = 0;
        for (auto it = value.begin(); it != value.end(); ++it, ++i) {
            if (i != 0) out += ", ";
            out += it.key() + ": " + DartToString(it.value());
        }
        return out + "}";
    }
    return value.dump();
}

std::optional<StringSet> BrowserSet(const MatchValue& input) {
    if (input.attribute == nullptr || !input.attribute->is_array()) return std::nullopt;
    StringSet set;
    for (const auto& item : *input.attribute) set.insert(DartToString(item));
    return set;
}

Int128 Truncate(const Int128& value, DataType dt, std::uint32_t unit) {
    return dt == DataType::kNumber ? value : value.FloorToMultiple(unit);
}

Number TruncateNumber(const Number& value, DataType dt, double unit) {
    if (dt == DataType::kDatetime && std::holds_alternative<double>(value)) {
        const double f = std::get<double>(value);
        double rem = std::fmod(f, unit);
        if (rem != 0.0 && rem < 0.0) rem += unit;
        return f - rem;
    }
    return value;
}

std::optional<int> Cmp(const Int128& input, const Number& value) {
    if (std::holds_alternative<Int128>(value)) return Compare(input, std::get<Int128>(value));
    return CmpIntFloat(input, std::get<double>(value));
}

std::optional<bool> DecodeBool(const MatchValue& input, AttributeRules rules) {
    if (input.attribute != nullptr && input.attribute->is_boolean()) return input.attribute->get<bool>();
    if (input.attribute != nullptr && !input.attribute->is_string()) return std::nullopt;
    std::string s = AsString(input);
    for (auto& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    if (rules == AttributeRules::kServer) {
        const auto ws = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
        std::size_t first = 0;
        std::size_t last = s.size();
        while (first < last && ws(s[first])) ++first;
        while (last > first && ws(s[last - 1])) --last;
        s = s.substr(first, last - first);
    }
    if (s == "true") return true;
    if (s == "false") return false;
    return std::nullopt;
}

bool BoolEquals(bool decoded, const Json& expected) {
    if (expected.is_boolean()) return expected.get<bool>() == decoded;
    if (expected.is_number()) return expected.get<double>() == (decoded ? 1.0 : 0.0);
    return false;
}

bool Ge(std::optional<int> o) { return o && *o >= 0; }
bool Le(std::optional<int> o) { return o && *o <= 0; }

// The browser rules ---------------------------------------------------------------------------
//
// These follow the JavaScript browser SDK: every number is a double, a date attribute is epoch
// milliseconds, and a date is cut to the minute (to the day for "equal to") before it is compared.

constexpr double kMinuteMs = 60000.0;
constexpr double kDayMs = 86400000.0;

double ToDouble(const Number& n) {
    return std::holds_alternative<double>(n) ? std::get<double>(n) : std::get<Int128>(n).ToDouble();
}

// A number, or a string of digits as the server rules also read it. nullopt for anything else
// and for NaN and infinity, which no rule matches (the Dart SDK reads them as invalid too).
std::optional<double> AsDouble(const MatchValue& input) {
    if (input.attribute == nullptr) {
        const auto i = ParseInt(input.key);
        return i ? std::optional<double>(i->ToDouble()) : std::nullopt;
    }
    const Json& v = *input.attribute;
    if (v.is_number()) {
        const double d = v.get<double>();
        return std::isfinite(d) ? std::optional<double>(d) : std::nullopt;
    }
    if (v.is_string()) {
        const auto i = ParseInt(v.get_ref<const std::string&>());
        return i ? std::optional<double>(i->ToDouble()) : std::nullopt;
    }
    return std::nullopt;
}

// The start of the minute or day that holds `ms`. A fraction of a millisecond is dropped first.
double CutTo(double ms, double unit) { return std::floor(std::trunc(ms) / unit) * unit; }

bool MatchBrowserNumeric(const kind::Numeric& m, const MatchValue& input) {
    auto value = AsDouble(input);
    if (!value) return false;
    double rule = ToDouble(m.value);
    if (m.data_type == DataType::kDatetime) {
        if (!std::isfinite(*value) || !std::isfinite(rule)) return false;
        const double unit = m.op == NumericOp::kEqualTo ? kDayMs : kMinuteMs;
        value = CutTo(*value, unit);
        rule = CutTo(rule, unit);
    }
    switch (m.op) {
        case NumericOp::kEqualTo: return *value == rule;
        case NumericOp::kGreaterThanOrEqual: return *value >= rule;
        case NumericOp::kLessThanOrEqual: return *value <= rule;
    }
    return false;
}

bool MatchBrowserBetween(const kind::Between& m, const MatchValue& input) {
    auto value = AsDouble(input);
    if (!value) return false;
    double start = ToDouble(m.start);
    double end = ToDouble(m.end);
    if (m.data_type == DataType::kDatetime) {
        if (!std::isfinite(*value) || !std::isfinite(start) || !std::isfinite(end)) return false;
        value = CutTo(*value, kMinuteMs);
        start = CutTo(start, kMinuteMs);
        end = CutTo(end, kMinuteMs);
    }
    return *value >= start && *value <= end;
}

}  // namespace

void ValidateMatcherDto(const Json& raw) {
    field::RequireObject(raw, "matcher");
    field::AsString(field::Required(raw, "matcherType"), "matcherType");
    field::AsBool(field::Required(raw, "negate"), "negate");
    if (const Json* ks = field::Optional(raw, "keySelector")) {
        field::RequireObject(*ks, "keySelector");
        field::OptionalString(*ks, "attribute");
    }
    if (const Json* d = field::Optional(raw, "userDefinedSegmentMatcherData")) {
        field::AsString(field::Required(*d, "segmentName"), "segmentName");
    }
    if (const Json* d = field::Optional(raw, "userDefinedLargeSegmentMatcherData")) {
        field::AsString(field::Required(*d, "largeSegmentName"), "largeSegmentName");
    }
    if (const Json* d = field::Optional(raw, "whitelistMatcherData")) {
        field::RequireArray(field::Required(*d, "whitelist"), "whitelist");
    }
    if (const Json* d = field::Optional(raw, "unaryNumericMatcherData")) {
        field::AsString(field::Required(*d, "dataType"), "dataType");
        field::AsF64(field::Required(*d, "value"), "value");
    }
    if (const Json* d = field::Optional(raw, "betweenMatcherData")) {
        field::AsString(field::Required(*d, "dataType"), "dataType");
        field::AsF64(field::Required(*d, "start"), "start");
        field::AsF64(field::Required(*d, "end"), "end");
    }
    if (const Json* d = field::Optional(raw, "dependencyMatcherData")) {
        field::AsString(field::Required(*d, "split"), "split");
        const Json& ts = field::Required(*d, "treatments");
        field::RequireArray(ts, "treatments");
        for (const auto& t : ts) field::AsString(t, "treatments");
    }
    field::OptionalString(raw, "stringMatcherData");
    if (const Json* d = field::Optional(raw, "betweenStringMatcherData")) {
        field::AsString(field::Required(*d, "start"), "start");
        field::AsString(field::Required(*d, "end"), "end");
    }
}

std::optional<bool> MatchInput(const MatcherKind& k, const MatchValue& input) {
    if (const auto* m = std::get_if<kind::Whitelist>(&k)) {
        return m->items.count(AsString(input)) > 0;
    }
    if (const auto* m = std::get_if<kind::Numeric>(&k)) {
        if (m->rules == AttributeRules::kBrowser) return MatchBrowserNumeric(*m, input);
        const auto i = AsInt(input);
        if (!i) return false;
        const bool eq = m->op == NumericOp::kEqualTo;
        const auto ord = Cmp(Truncate(*i, m->data_type, eq ? 86400 : 60),
                             TruncateNumber(m->value, m->data_type, eq ? 86400.0 : 60.0));
        switch (m->op) {
            case NumericOp::kEqualTo: return ord && *ord == 0;
            case NumericOp::kGreaterThanOrEqual: return Ge(ord);
            case NumericOp::kLessThanOrEqual: return Le(ord);
        }
        return false;
    }
    if (const auto* m = std::get_if<kind::Between>(&k)) {
        if (m->rules == AttributeRules::kBrowser) return MatchBrowserBetween(*m, input);
        const auto i = AsInt(input);
        if (!i) return false;
        const Int128 v = Truncate(*i, m->data_type, 60);
        return Ge(Cmp(v, TruncateNumber(m->start, m->data_type, 60.0))) &&
               Le(Cmp(v, TruncateNumber(m->end, m->data_type, 60.0)));
    }
    if (const auto* m = std::get_if<kind::Set>(&k)) {
        StringSet set;
        bool other = false;
        if (m->rules == AttributeRules::kBrowser) {
            auto parsed = BrowserSet(input);
            if (!parsed) return false;
            set = std::move(*parsed);
        } else {
            auto parsed = ServerSet(input);
            if (!parsed) return false;
            set = std::move(parsed->first);
            other = parsed->second;
        }
        const auto in_items = [&](const std::string& s) { return m->items.count(s) > 0; };
        const auto in_set = [&](const std::string& s) { return set.count(s) > 0; };
        switch (m->op) {
            case SetOp::kEqualTo:
                return !other && set.size() == m->items.size() && std::all_of(set.begin(), set.end(), in_items);
            case SetOp::kPartOf: return !other && !set.empty() && std::all_of(set.begin(), set.end(), in_items);
            case SetOp::kContainsAll:
                return (m->rules == AttributeRules::kServer || !m->items.empty()) &&
                       std::all_of(m->items.begin(), m->items.end(), in_set);
            case SetOp::kContainsAny: return std::any_of(m->items.begin(), m->items.end(), in_set);
        }
        return false;
    }
    if (const auto* m = std::get_if<kind::String>(&k)) {
        const std::string s = AsString(input);
        const std::string_view sv(s);
        return std::any_of(m->items.begin(), m->items.end(), [&](const std::string& item) {
            switch (m->op) {
                case StringOp::kStartsWith: return sv.substr(0, item.size()) == item;
                case StringOp::kEndsWith: return sv.size() >= item.size() && sv.substr(sv.size() - item.size()) == item;
                case StringOp::kContains: return sv.find(item) != std::string_view::npos;
            }
            return false;
        });
    }
    if (const auto* m = std::get_if<kind::Boolean>(&k)) {
        const auto b = DecodeBool(input, m->rules);
        return b && BoolEquals(*b, m->expected);
    }
    if (const auto* m = std::get_if<kind::Regex>(&k)) {
        return m->regex->IsMatch(AsString(input));
    }
    if (const auto* m = std::get_if<kind::Semver>(&k)) {
        if (!m->value) return false;
        const auto i = Semver::Parse(AsString(input));
        if (!i) return false;
        switch (m->op) {
            case SemverOp::kEqualTo: return i->version() == m->value->version();
            case SemverOp::kGreaterThanOrEqual: return i->Compare(*m->value) >= 0;
            case SemverOp::kLessThanOrEqual: return i->Compare(*m->value) <= 0;
        }
        return false;
    }
    if (const auto* m = std::get_if<kind::BetweenSemver>(&k)) {
        if (!m->start || !m->end) return false;
        const auto i = Semver::Parse(AsString(input));
        return i && m->start->Compare(*i) <= 0 && m->end->Compare(*i) >= 0;
    }
    if (const auto* m = std::get_if<kind::InListSemver>(&k)) {
        const auto i = Semver::Parse(AsString(input));
        return i && m->versions.count(i->version()) > 0;
    }
    return std::nullopt;
}

}  // namespace split::core
