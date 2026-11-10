#ifndef SPLIT_CORE_PYCOMPAT_HPP_
#define SPLIT_CORE_PYCOMPAT_HPP_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "core/int128.hpp"

namespace split::core {

// Python's str.isspace for a single code point.
bool IsPySpace(char32_t cp) noexcept;

// Python's str.strip() with no arguments.
std::string_view PyStrip(std::string_view text);

// Parses an integer the way Python's int(str) does (ASCII digits only): surrounding
// whitespace, an optional sign and single underscores between digits are accepted.
// Returns the sign and the digits without leading zeros.
std::optional<std::pair<bool, std::string>> ParseIntDigits(std::string_view text);

// int(str), saturating at the i128 range.
std::optional<Int128> ParseInt(std::string_view text);

// Compares two non-negative decimal digit strings without leading zeros. Returns -1, 0 or 1.
int CmpDigits(std::string_view a, std::string_view b) noexcept;

// Exact comparison between an integer and a float, as Python does it. nullopt for NaN.
std::optional<int> CmpIntFloat(const Int128& i, double f) noexcept;

// int(f) for a float, truncating toward zero. Python's int is unbounded; this saturates at the int64
// range (NaN gives 0) so the result is the same on every CPU: a plain cast of an out-of-range float
// is undefined behaviour, and ARM and x86 differ on it.
std::int64_t TruncateToInt64(double f) noexcept;

// Python's repr(float).
std::string FloatRepr(double f);

}  // namespace split::core

#endif
