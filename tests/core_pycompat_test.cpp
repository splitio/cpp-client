#include <cmath>
#include <limits>
#include <string>

#include "check.hpp"
#include "core/pycompat.hpp"

using namespace split::core;

namespace {

bool ParsesTo(const char* text, std::int64_t want) {
    auto got = ParseInt(text);
    return got && *got == Int128::FromI64(want);
}

}  // namespace

SPLIT_TEST(pycompat_parse_int_like_python) {
    CHECK(ParsesTo("42", 42));
    CHECK(ParsesTo("  -7\t", -7));
    CHECK(ParsesTo("+1_000", 1000));
    CHECK(ParsesTo("-0", 0));
    CHECK(ParsesTo("007", 7));
    CHECK(!ParseInt(""));
    CHECK(!ParseInt("_1"));
    CHECK(!ParseInt("1_"));
    CHECK(!ParseInt("1__0"));
    CHECK(!ParseInt("1.5"));
    CHECK(!ParseInt("0x10"));
    // Python's int() takes any Unicode decimal digit (category Nd): Arabic-Indic, Devanagari,
    // fullwidth, mathematical bold. Found by differential testing against the Python SDK.
    CHECK(ParsesTo("\xd9\xa3", 3));
    CHECK(ParsesTo("\xd9\xa1\xd9\xa2\xd9\xa3", 123));
    CHECK(ParsesTo("-\xe0\xa5\xa7_\xe0\xa5\xa8", -12));
    CHECK(ParsesTo("\xef\xbc\x91\xef\xbc\x92", 12));
    CHECK(ParsesTo("1\xd9\xa2", 12));
    CHECK(ParsesTo("\xf0\x9d\x9f\x8e\xf0\x9d\x9f\x97", 9));
    // Superscript two is numeric to isnumeric() but not a decimal digit, so int() rejects it.
    CHECK(!ParseInt("\xc2\xb2"));
    CHECK(!ParseInt("\xe2\x85\xa0"));
    // U+2003 EM SPACE and U+001F are Python whitespace.
    CHECK(
        ParsesTo("\xe2\x80\x83"
                 "5\x1f",
                 5));
}

SPLIT_TEST(pycompat_parse_int_saturates_at_i128) {
    auto huge = ParseInt("999999999999999999999999999999999999999999999");
    CHECK(huge && *huge == Int128::Max());
    auto exact = ParseInt("170141183460469231731687303715884105727");
    CHECK(exact && *exact == Int128::Max());
    auto big = ParseInt("18446744073709551616");
    CHECK(big && Compare(*big, Int128::FromU64(std::numeric_limits<std::uint64_t>::max())) > 0);
}

SPLIT_TEST(pycompat_int_float_comparison) {
    CHECK_EQ(*CmpIntFloat(Int128::FromI64(3), 3.0), 0);
    CHECK_EQ(*CmpIntFloat(Int128::FromI64(3), 3.5), -1);
    CHECK_EQ(*CmpIntFloat(Int128::FromI64(4), 3.5), 1);
    CHECK_EQ(*CmpIntFloat(Int128::FromI64(-4), -3.5), -1);
    CHECK_EQ(*CmpIntFloat(Int128::FromI64(-3), -3.5), 1);
    CHECK_EQ(*CmpIntFloat(Int128::Max(), 1e39), -1);
    CHECK_EQ(*CmpIntFloat(Int128::Max(), 1.7e38), 1);
    constexpr double kInt128Limit = 170141183460469231731687303715884105728.0;
    CHECK_EQ(*CmpIntFloat(Int128::Max(), kInt128Limit), -1);
    const auto minimum = Int128::FromDigits("170141183460469231731687303715884105728", true);
    CHECK(minimum.has_value());
    CHECK_EQ(*CmpIntFloat(*minimum, -kInt128Limit), 0);
    CHECK_EQ(*CmpIntFloat(Int128::FromI64(0), -1e39), 1);
    CHECK(!CmpIntFloat(Int128::FromI64(1), std::nan("")));
}

SPLIT_TEST(pycompat_floor_to_multiple) {
    CHECK(Int128::FromI64(7).FloorToMultiple(5) == Int128::FromI64(5));
    CHECK(Int128::FromI64(-7).FloorToMultiple(5) == Int128::FromI64(-10));
    CHECK(Int128::FromI64(-10).FloorToMultiple(5) == Int128::FromI64(-10));
    CHECK(Int128::FromI64(1700000123).FloorToMultiple(60) == Int128::FromI64(1700000100));
    auto big = *ParseInt("36893488147419103232");  // 2^65, divisible by 64 but not by 60
    CHECK(Compare(big.FloorToMultiple(60), big) < 0);
}

SPLIT_TEST(pycompat_float_repr_like_python) {
    CHECK_EQ(FloatRepr(1.0), std::string("1.0"));
    CHECK_EQ(FloatRepr(0.1), std::string("0.1"));
    CHECK_EQ(FloatRepr(-2.5), std::string("-2.5"));
    CHECK_EQ(FloatRepr(1e16), std::string("1e+16"));
    CHECK_EQ(FloatRepr(1234567890123456.0), std::string("1234567890123456.0"));
    CHECK_EQ(FloatRepr(0.0001), std::string("0.0001"));
    CHECK_EQ(FloatRepr(0.00001), std::string("1e-05"));
    CHECK_EQ(FloatRepr(1.5e300), std::string("1.5e+300"));
    CHECK_EQ(FloatRepr(0.0), std::string("0.0"));
    CHECK_EQ(FloatRepr(std::numeric_limits<double>::infinity()), std::string("Infinity"));
}

SPLIT_TEST(pycompat_strip_and_digits) {
    CHECK_EQ(std::string(PyStrip("  a b \n")), std::string("a b"));
    CHECK_EQ(std::string(PyStrip(" \t ")), std::string(""));
    CHECK_EQ(CmpDigits("10", "9"), 1);
    CHECK_EQ(CmpDigits("12", "13"), -1);
    CHECK_EQ(CmpDigits("5", "5"), 0);
}

// int(float) truncates toward zero. Python's int has no limit; this one saturates at the int64 range, and
// the same on every CPU (a plain cast is undefined for a value out of range and differs between ARM and x86).
SPLIT_TEST(pycompat_float_to_int64_truncates_and_saturates) {
    const auto max = std::numeric_limits<std::int64_t>::max();
    const auto min = std::numeric_limits<std::int64_t>::min();
    CHECK_EQ(TruncateToInt64(0.0), static_cast<std::int64_t>(0));
    CHECK_EQ(TruncateToInt64(5.9), static_cast<std::int64_t>(5));
    CHECK_EQ(TruncateToInt64(-5.9), static_cast<std::int64_t>(-5));
    CHECK_EQ(TruncateToInt64(-0.5), static_cast<std::int64_t>(0));
    CHECK_EQ(TruncateToInt64(1e18), static_cast<std::int64_t>(1000000000000000000));
    CHECK_EQ(TruncateToInt64(9.3e18), max);
    CHECK_EQ(TruncateToInt64(2.2e24), max);
    CHECK_EQ(TruncateToInt64(-9.3e18), min);
    CHECK_EQ(TruncateToInt64(-2.2e24), min);
    CHECK_EQ(TruncateToInt64(std::numeric_limits<double>::infinity()), max);
    CHECK_EQ(TruncateToInt64(-std::numeric_limits<double>::infinity()), min);
    CHECK_EQ(TruncateToInt64(std::nan("")), static_cast<std::int64_t>(0));
}

SPLIT_TEST(pycompat_space_and_strip_boundaries) {
    CHECK(IsPySpace(0x1C));
    CHECK(IsPySpace(0x1F));
    CHECK(!IsPySpace(0x1B));
    CHECK(!IsPySpace(0x20 + 1));
    CHECK(IsPySpace(0x20));
    CHECK(IsPySpace(0x85));
    CHECK_EQ(std::string(PyStrip("abc")), std::string("abc"));
    CHECK_EQ(std::string(PyStrip("\x1c abc \x1f")), std::string("abc"));
    CHECK_EQ(std::string(PyStrip("   ")), std::string(""));
}

SPLIT_TEST(pycompat_int_float_comparison_at_the_far_ends) {
    const Int128 zero = Int128::FromI64(0);
    CHECK(CmpIntFloat(zero, 1.7e38) == -1);
    CHECK(CmpIntFloat(zero, 1.0e39) == -1);
    CHECK(CmpIntFloat(zero, -1.7e38) == 1);
    CHECK(CmpIntFloat(zero, -1.0e39) == 1);
    CHECK(CmpIntFloat(Int128::FromI64(1), 1.5) == -1);
    CHECK(CmpIntFloat(Int128::FromI64(2), 1.5) == 1);
    CHECK(CmpIntFloat(Int128::FromI64(1), 1.0) == 0);
    CHECK(CmpIntFloat(Int128::FromI64(-2), -1.5) == -1);
    CHECK(!CmpIntFloat(zero, std::nan("")));
}

SPLIT_TEST(pycompat_float_repr_switches_to_exponent_notation_like_python) {
    CHECK_EQ(FloatRepr(0.0001), std::string("0.0001"));
    CHECK_EQ(FloatRepr(0.00001), std::string("1e-05"));
    CHECK_EQ(FloatRepr(-0.000025), std::string("-2.5e-05"));
    CHECK_EQ(FloatRepr(123456789012345.0), std::string("123456789012345.0"));
    CHECK_EQ(FloatRepr(1e15), std::string("1000000000000000.0"));
    CHECK_EQ(FloatRepr(1e16), std::string("1e+16"));
    CHECK_EQ(FloatRepr(1.5e300), std::string("1.5e+300"));
    CHECK_EQ(FloatRepr(5e-324), std::string("5e-324"));
    CHECK_EQ(FloatRepr(1.0), std::string("1.0"));
    CHECK_EQ(FloatRepr(-0.5), std::string("-0.5"));
    CHECK_EQ(TruncateToInt64(9223372036854775808.0), INT64_MAX);
    CHECK_EQ(TruncateToInt64(-9223372036854775808.0), INT64_MIN);
    CHECK_EQ(TruncateToInt64(1.9), static_cast<std::int64_t>(1));
    CHECK_EQ(TruncateToInt64(-1.9), static_cast<std::int64_t>(-1));
}
