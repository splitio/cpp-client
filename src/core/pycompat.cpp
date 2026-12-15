#include "core/pycompat.hpp"

#include <charconv>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <system_error>

#include "core/unicode.hpp"

namespace split::core {

std::int64_t TruncateToInt64(double f) noexcept {
    if (std::isnan(f)) return 0;
    // 2^63 is exactly representable; anything at or above it, or below -2^63, is out of range.
    constexpr double kLimit = 9223372036854775808.0;
    if (f >= kLimit) return INT64_MAX;
    if (f < -kLimit) return INT64_MIN;
    return static_cast<std::int64_t>(f);
}

bool IsPySpace(char32_t cp) noexcept { return IsWhitespace(cp) || (cp >= 0x1C && cp <= 0x1F); }

std::string_view PyStrip(std::string_view text) {
    std::size_t begin = 0;
    std::size_t end = 0;
    bool seen = false;
    std::size_t i = 0;
    while (i < text.size()) {
        const std::size_t start = i;
        const char32_t cp = NextCodePoint(text, i);
        if (!IsPySpace(cp)) {
            if (!seen) {
                begin = start;
                seen = true;
            }
            end = i;
        }
    }
    return seen ? text.substr(begin, end - begin) : std::string_view();
}

std::optional<std::pair<bool, std::string>> ParseIntDigits(std::string_view text) {
    const std::string_view trimmed = PyStrip(text);
    if (trimmed.empty()) {
        return std::nullopt;
    }
    bool negative = false;
    std::string_view body = trimmed;
    if (trimmed.front() == '-') {
        negative = true;
        body.remove_prefix(1);
    } else if (trimmed.front() == '+') {
        body.remove_prefix(1);
    }
    if (body.empty() || body.front() == '_' || body.back() == '_' || body.find("__") != std::string_view::npos) {
        return std::nullopt;
    }
    std::string digits;
    digits.reserve(body.size());
    for (std::size_t i = 0; i < body.size();) {
        const char32_t cp = NextCodePoint(body, i);
        const int digit = DecimalDigitValue(cp);
        if (digit >= 0) {
            digits.push_back(static_cast<char>('0' + digit));
        } else if (cp != U'_') {
            return std::nullopt;
        }
    }
    const std::size_t first = digits.find_first_not_of('0');
    std::string normalized = first == std::string::npos ? std::string("0") : digits.substr(first);
    const bool is_zero = normalized == "0";
    return std::make_pair(negative && !is_zero, std::move(normalized));
}

std::optional<Int128> ParseInt(std::string_view text) {
    auto parsed = ParseIntDigits(text);
    if (!parsed) {
        return std::nullopt;
    }
    return Int128::FromDigits(parsed->second, parsed->first);
}

int CmpDigits(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return a.size() < b.size() ? -1 : 1;
    }
    const int c = a.compare(b);
    return c < 0 ? -1 : (c > 0 ? 1 : 0);
}

std::optional<int> CmpIntFloat(const Int128& i, double f) noexcept {
    if (std::isnan(f)) {
        return std::nullopt;
    }
    constexpr double kInt128Limit = 170141183460469231731687303715884105728.0;  // 2^127
    if (f >= kInt128Limit) {
        return -1;
    }
    if (f <= -kInt128Limit) {
        return 1;
    }
    const double floor = std::floor(f);
    const int c = Compare(i, Int128::FromFloor(f));
    if (c == 0 && f > floor) {
        return -1;
    }
    return c;
}

std::string FloatRepr(double f) {
    if (std::isnan(f)) {
        return "NaN";
    }
    if (std::isinf(f)) {
        return f > 0 ? "Infinity" : "-Infinity";
    }
    char buf[64];
    const auto res = std::to_chars(buf, buf + sizeof(buf), f, std::chars_format::scientific);
    const std::string_view sci(buf, static_cast<std::size_t>(res.ptr - buf));
    const std::size_t e = sci.find('e');
    std::string_view mantissa = sci.substr(0, e);
    const int exp = std::atoi(std::string(sci.substr(e + 1)).c_str());
    std::string sign;
    if (!mantissa.empty() && mantissa.front() == '-') {
        sign = "-";
        mantissa.remove_prefix(1);
    }
    std::string digits;
    for (char c : mantissa) {
        if (c != '.') {
            digits.push_back(c);
        }
    }
    if (exp >= -4 && exp < 16) {
        const int point = exp + 1;
        std::string body;
        if (point <= 0) {
            body = "0." + std::string(static_cast<std::size_t>(-point), '0') + digits;
        } else if (static_cast<std::size_t>(point) >= digits.size()) {
            body = digits + std::string(static_cast<std::size_t>(point) - digits.size(), '0') + ".0";
        } else {
            body = digits.substr(0, static_cast<std::size_t>(point)) + "." +
                   digits.substr(static_cast<std::size_t>(point));
        }
        return sign + body;
    }
    std::string m = digits.size() > 1 ? digits.substr(0, 1) + "." + digits.substr(1) : digits;
    const int a = exp < 0 ? -exp : exp;
    std::string e2 = std::to_string(a);
    if (e2.size() < 2) {
        e2.insert(0, "0");
    }
    return sign + m + "e" + (exp < 0 ? "-" : "+") + e2;
}

}  // namespace split::core
