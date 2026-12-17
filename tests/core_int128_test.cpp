#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "check.hpp"
#include "core/int128.hpp"

// Int128 is a portable stand-in for a compiler's 128-bit integer, so where the compiler has one the
// results are checked against it over a spread of values: small ones, those around the 64-bit
// limits, and large random ones.

using split::core::Int128;

#ifdef __SIZEOF_INT128__

namespace {

// `__extension__` keeps -Wpedantic quiet about the compiler's own 128-bit types.
__extension__ typedef __int128 Ref;
__extension__ typedef unsigned __int128 URef;

std::string Decimal(Ref v) {
    if (v == 0) return "0";
    const bool negative = v < 0;
    URef m = negative ? URef(0) - static_cast<URef>(v) : static_cast<URef>(v);
    std::string out;
    while (m != 0) {
        out.insert(out.begin(), static_cast<char>('0' + static_cast<int>(m % 10)));
        m /= 10;
    }
    return negative ? "-" + out : out;
}

Int128 From(Ref v) {
    const bool negative = v < 0;
    const std::string digits = Decimal(negative ? -v : v);
    return *Int128::FromDigits(digits, negative);
}

int Sign(Ref a, Ref b) { return a < b ? -1 : (a > b ? 1 : 0); }

struct Rng {
    std::uint64_t state = 88172645463325252ULL;
    std::uint64_t Next() {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return state;
    }
};

std::vector<Ref> Samples() {
    std::vector<Ref> out;
    const Ref two63 = Ref(1) << 63;
    const Ref two64 = Ref(1) << 64;
    for (Ref base : {Ref(0), Ref(1), two63 - 1, two63, two63 + 1, two64 - 1, two64, two64 + 1, Ref(1) << 96,
                     (Ref(1) << 126) + 12345}) {
        for (Ref delta : {Ref(-2), Ref(-1), Ref(0), Ref(1), Ref(2)}) {
            out.push_back(base + delta);
            out.push_back(-(base + delta));
        }
    }
    Rng rng;
    for (int i = 0; i < 400; ++i) {
        const int bits = 1 + static_cast<int>(rng.Next() % 126);
        URef raw = (static_cast<URef>(rng.Next()) << 64) | rng.Next();
        raw >>= (128 - bits);
        const Ref v = static_cast<Ref>(raw);
        out.push_back(rng.Next() % 2 ? v : -v);
    }
    return out;
}

}  // namespace

SPLIT_TEST(int128_decimal_round_trips_against_the_compiler_type) {
    for (Ref v : Samples()) {
        const std::string text = Decimal(v);
        CHECK_EQ(From(v).ToDecimal(), text);
    }
    CHECK_EQ(Int128().ToDecimal(), std::string("0"));
}

SPLIT_TEST(int128_compare_matches_the_compiler_type) {
    const auto samples = Samples();
    for (std::size_t i = 0; i < samples.size(); i += 3) {
        for (std::size_t j = 0; j < samples.size(); j += 5) {
            CHECK_EQ(Compare(From(samples[i]), From(samples[j])), Sign(samples[i], samples[j]));
        }
    }
}

SPLIT_TEST(int128_floor_to_multiple_matches_the_compiler_type) {
    const std::uint32_t units[] = {1, 2, 3, 7, 60, 1000, 86400, 3600000, 4294967295u};
    for (Ref v : Samples()) {
        for (std::uint32_t unit : units) {
            const Ref u = unit;
            const Ref want = v - (((v % u) + u) % u);
            CHECK_EQ(From(v).FloorToMultiple(unit).ToDecimal(), Decimal(want));
        }
    }
}

SPLIT_TEST(int128_from_floor_matches_the_compiler_type) {
    const double values[] = {0.0,
                             0.5,
                             -0.5,
                             1.0,
                             -1.0,
                             1.5,
                             -1.5,
                             123456789.75,
                             -123456789.75,
                             9007199254740993.0,
                             -9007199254740993.0,
                             1.8446744073709552e19,
                             -1.8446744073709552e19,
                             3.5e19,
                             -3.5e19,
                             1.0e30,
                             -1.0e30,
                             1.5e38,
                             -1.5e38};
    for (double f : values) {
        const double fl = std::floor(f);
        CHECK_EQ(Int128::FromFloor(f).ToDecimal(), Decimal(static_cast<Ref>(fl)));
    }
}

SPLIT_TEST(int128_to_double_is_close_to_the_compiler_type) {
    for (Ref v : Samples()) {
        const double want = static_cast<double>(v);
        const double got = From(v).ToDouble();
        const double scale = std::max(1.0, std::fabs(want));
        CHECK(std::fabs(got - want) <= scale * 1e-15);
    }
}

#endif  // __SIZEOF_INT128__

SPLIT_TEST(int128_reads_digits_and_saturates) {
    CHECK(!Int128::FromDigits("12a", false));
    CHECK(!Int128::FromDigits("-1", false));
    CHECK(!Int128::FromDigits(" 1", false));
    CHECK(Int128::FromDigits("0123", false) == Int128::FromI64(123));
    CHECK(Int128::FromDigits("170141183460469231731687303715884105727", false) == Int128::Max());
    // anything larger saturates to the maximum
    CHECK(*Int128::FromDigits("170141183460469231731687303715884105728", false) == Int128::Max());
    CHECK(*Int128::FromDigits("99999999999999999999999999999999999999999999", false) == Int128::Max());
    CHECK_EQ(Int128::Max().ToDecimal(), std::string("170141183460469231731687303715884105727"));
}

SPLIT_TEST(int128_accepts_and_saturates_to_the_negative_endpoint) {
    const std::string minimum = "170141183460469231731687303715884105728";
    const auto value = Int128::FromDigits(minimum, true);
    CHECK(value.has_value());
    CHECK_EQ(value->ToDecimal(), "-" + minimum);
    CHECK(Compare(*value, Int128::Max()) < 0);
    const auto below_minimum = Int128::FromDigits("170141183460469231731687303715884105729", true);
    const auto far_below_minimum = Int128::FromDigits("99999999999999999999999999999999999999999999", true);
    CHECK(below_minimum == value);
    CHECK(far_below_minimum == value);
    const auto negative_maximum = Int128::FromDigits("170141183460469231731687303715884105727", true);
    CHECK(Compare(*value, *negative_maximum) < 0);
}

SPLIT_TEST(int128_negative_zero_is_zero) {
    const auto zero = Int128::FromDigits("0", true);
    CHECK(zero.has_value());
    CHECK(!zero->negative());
    CHECK(*zero == Int128());
    CHECK_EQ(zero->ToDecimal(), std::string("0"));
}

SPLIT_TEST(int128_converts_to_64_bit_only_when_it_fits) {
    constexpr std::int64_t kMin = INT64_MIN;
    constexpr std::int64_t kMax = INT64_MAX;
    CHECK(Int128::FromI64(kMin).ToI64() == kMin);
    CHECK(Int128::FromI64(kMax).ToI64() == kMax);
    CHECK(Int128::FromI64(-1).ToI64() == -1);
    CHECK(Int128::FromI64(0).ToI64() == 0);
    // one past either end of int64
    CHECK(!Int128::FromDigits("9223372036854775808", false)->ToI64());
    CHECK(!Int128::FromDigits("9223372036854775809", true)->ToI64());
    CHECK(Int128::FromDigits("9223372036854775808", true)->ToI64() == kMin);
    CHECK(!Int128::FromDigits("18446744073709551616", false)->ToI64());
    CHECK(Int128::FromU64(UINT64_MAX).ToU64() == UINT64_MAX);
    CHECK(!Int128::FromDigits("18446744073709551616", false)->ToU64());
    CHECK(!Int128::FromI64(-1).ToU64());
    CHECK(Int128::FromU64(UINT64_MAX).ToI64() == std::nullopt);
}
