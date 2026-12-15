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
    CHECK(!ParseInt("\xd9\xa3"));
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
