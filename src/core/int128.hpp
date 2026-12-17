#ifndef SPLIT_CORE_INT128_HPP_
#define SPLIT_CORE_INT128_HPP_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace split::core {

// Signed integer in the range Rust's i128 holds, stored as sign and 128-bit magnitude.
// Portable, so MSVC (which has no __int128) runs the same code as gcc and clang. Only the
// operations integer matchers need are provided.
class Int128 {
public:
    constexpr Int128() noexcept = default;

    static Int128 FromI64(std::int64_t v) noexcept;
    static Int128 FromU64(std::uint64_t v) noexcept;
    // 2^127 - 1, Rust's i128::MAX.
    static Int128 Max() noexcept;
    // Decimal digits without sign, saturating at the applicable i128 endpoint.
    // Returns nullopt if any byte is not a digit.
    static std::optional<Int128> FromDigits(std::string_view digits, bool negative) noexcept;
    // floor(f) for a finite f with |f| < 1.7e38.
    static Int128 FromFloor(double f) noexcept;

    bool negative() const noexcept { return negative_; }

    // value - value.rem_euclid(unit), for 0 < unit.
    Int128 FloorToMultiple(std::uint32_t unit) const noexcept;

    // Python's str(int): decimal digits, with a leading '-' when negative.
    std::string ToDecimal() const;
    // The value as int64 or uint64 when it fits, nullopt otherwise.
    std::optional<std::int64_t> ToI64() const noexcept;
    std::optional<std::uint64_t> ToU64() const noexcept;
    // Approximates Rust's `i128 as f64`. Above 2^64 the last bit can differ, because two roundings happen.
    double ToDouble() const noexcept;

    friend int Compare(const Int128& a, const Int128& b) noexcept;
    friend bool operator==(const Int128& a, const Int128& b) noexcept { return Compare(a, b) == 0; }
    friend bool operator!=(const Int128& a, const Int128& b) noexcept { return Compare(a, b) != 0; }

private:
    Int128(bool negative, std::uint64_t hi, std::uint64_t lo) noexcept;

    bool negative_ = false;
    std::uint64_t hi_ = 0;
    std::uint64_t lo_ = 0;
};

}  // namespace split::core

#endif
