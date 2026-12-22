#include "core/int128.hpp"

#include <cmath>
#include <limits>
#include <vector>

namespace split::core {

namespace {

constexpr std::uint64_t kMaxHi = 0x7FFFFFFFFFFFFFFFULL;
constexpr std::uint64_t kMaxLo = 0xFFFFFFFFFFFFFFFFULL;

int CompareMagnitude(std::uint64_t ahi, std::uint64_t alo, std::uint64_t bhi, std::uint64_t blo) noexcept {
    if (ahi != bhi) {
        return ahi < bhi ? -1 : 1;
    }
    if (alo != blo) {
        return alo < blo ? -1 : 1;
    }
    return 0;
}

}  // namespace

Int128::Int128(bool negative, std::uint64_t hi, std::uint64_t lo) noexcept
    : negative_(negative && (hi != 0 || lo != 0)), hi_(hi), lo_(lo) {}

Int128 Int128::FromI64(std::int64_t v) noexcept {
    if (v >= 0) {
        return Int128(false, 0, static_cast<std::uint64_t>(v));
    }
    return Int128(true, 0, static_cast<std::uint64_t>(-(v + 1)) + 1);
}

Int128 Int128::FromU64(std::uint64_t v) noexcept { return Int128(false, 0, v); }

Int128 Int128::Max() noexcept { return Int128(false, kMaxHi, kMaxLo); }

std::optional<Int128> Int128::FromDigits(std::string_view digits, bool negative) noexcept {
    if (digits.empty()) {
        return std::nullopt;
    }
    std::uint64_t hi = 0;
    std::uint64_t lo = 0;
    // The negative range has one extra value: -2^127 is valid even though +2^127 is not.
    const std::uint64_t limit_hi = negative ? kMaxHi + 1 : kMaxHi;
    const std::uint64_t limit_lo = negative ? 0 : kMaxLo;
    bool saturated = false;
    for (char c : digits) {
        if (c < '0' || c > '9') {
            return std::nullopt;
        }
        if (saturated) {
            continue;
        }
        const auto d = static_cast<std::uint64_t>(c - '0');
        // (hi, lo) * 10 + d, using 32-bit limbs so no product overflows.
        std::uint64_t limbs[4] = {lo & 0xFFFFFFFFULL, lo >> 32, hi & 0xFFFFFFFFULL, hi >> 32};
        std::uint64_t carry = d;
        for (auto& limb : limbs) {
            const std::uint64_t v = limb * 10 + carry;
            limb = v & 0xFFFFFFFFULL;
            carry = v >> 32;
        }
        const std::uint64_t nlo = limbs[0] | (limbs[1] << 32);
        const std::uint64_t nhi = limbs[2] | (limbs[3] << 32);
        if (carry != 0 || CompareMagnitude(nhi, nlo, limit_hi, limit_lo) > 0) {
            hi = limit_hi;
            lo = limit_lo;
            saturated = true;
            continue;
        }
        hi = nhi;
        lo = nlo;
    }
    return Int128(negative, hi, lo);
}

Int128 Int128::FromFloor(double f) noexcept {
    const double fl = std::floor(f);
    const double m = std::fabs(fl);
    const double two64 = 18446744073709551616.0;
    const double hi = std::floor(m / two64);
    const double lo = m - hi * two64;
    return Int128(fl < 0, static_cast<std::uint64_t>(hi), static_cast<std::uint64_t>(lo));
}

Int128 Int128::FloorToMultiple(std::uint32_t unit) const noexcept {
    const std::uint64_t u = unit;
    const std::uint64_t two64_mod = (kMaxLo % u + 1) % u;
    const std::uint64_t mag_mod = ((hi_ % u) * two64_mod + lo_ % u) % u;
    if (mag_mod == 0) {
        return *this;
    }
    if (!negative_) {
        const std::uint64_t borrow = lo_ < mag_mod ? 1 : 0;
        return Int128(false, hi_ - borrow, lo_ - mag_mod);
    }
    // Negative: the result is -(|v| + (u - |v| mod u)).
    const std::uint64_t add = u - mag_mod;
    const std::uint64_t nlo = lo_ + add;
    const std::uint64_t carry = nlo < lo_ ? 1 : 0;
    return Int128(true, hi_ + carry, nlo);
}

std::string Int128::ToDecimal() const {
    std::uint32_t limbs[4] = {static_cast<std::uint32_t>(lo_), static_cast<std::uint32_t>(lo_ >> 32),
                              static_cast<std::uint32_t>(hi_), static_cast<std::uint32_t>(hi_ >> 32)};
    std::vector<std::uint32_t> chunks;
    while ((limbs[0] | limbs[1] | limbs[2] | limbs[3]) != 0) {
        std::uint64_t rem = 0;
        for (int i = 3; i >= 0; --i) {
            const std::uint64_t cur = (rem << 32) | limbs[i];
            limbs[i] = static_cast<std::uint32_t>(cur / 1000000000u);
            rem = cur % 1000000000u;
        }
        chunks.push_back(static_cast<std::uint32_t>(rem));
    }
    if (chunks.empty()) {
        return "0";
    }
    std::string out = negative_ ? "-" : "";
    out += std::to_string(chunks.back());
    for (std::size_t i = chunks.size() - 1; i-- > 0;) {
        const std::string part = std::to_string(chunks[i]);
        out.append(9 - part.size(), '0');
        out += part;
    }
    return out;
}

std::optional<std::int64_t> Int128::ToI64() const noexcept {
    constexpr std::uint64_t kI64Max = 0x7FFFFFFFFFFFFFFFULL;
    if (hi_ != 0) {
        return std::nullopt;
    }
    if (!negative_) {
        if (lo_ > kI64Max) {
            return std::nullopt;
        }
        return static_cast<std::int64_t>(lo_);
    }
    if (lo_ > kI64Max + 1) {
        return std::nullopt;
    }
    if (lo_ == kI64Max + 1) {
        return std::numeric_limits<std::int64_t>::min();
    }
    return -static_cast<std::int64_t>(lo_);
}

double Int128::ToDouble() const noexcept {
    const double magnitude = static_cast<double>(hi_) * 18446744073709551616.0 + static_cast<double>(lo_);
    return negative_ ? -magnitude : magnitude;
}

std::optional<std::uint64_t> Int128::ToU64() const noexcept {
    if (negative_ || hi_ != 0) {
        return std::nullopt;
    }
    return lo_;
}

int Compare(const Int128& a, const Int128& b) noexcept {
    if (a.negative_ != b.negative_) {
        return a.negative_ ? -1 : 1;
    }
    const int m = CompareMagnitude(a.hi_, a.lo_, b.hi_, b.lo_);
    return a.negative_ ? -m : m;
}

}  // namespace split::core
