#ifndef SPLIT_CORE_UNICODE_HPP_
#define SPLIT_CORE_UNICODE_HPP_

#include <string>
#include <string_view>
#include <vector>

namespace split::core {

// Decodes UTF-8 into code points. An invalid or truncated sequence becomes U+FFFD and decoding
// resumes at the next byte, so a malformed key never throws.
std::vector<char32_t> DecodeUtf8(std::string_view text);

// Decodes the code point starting at byte `i` and advances `i` past it. Requires i < size.
char32_t NextCodePoint(std::string_view text, std::size_t& i) noexcept;

void AppendUtf8(std::string& out, char32_t cp);

// Rust char::IsWhitespace (the Unicode White_Space property).
bool IsWhitespace(char32_t cp) noexcept;

// Python str.isnumeric() for one character (Numeric_Type Digit, Decimal or Numeric; includes CJK
// numerals such as U+4E00, which are not in general categories Nd, Nl or No).
bool IsNumeric(char32_t cp) noexcept;

// The value 0..9 of a Unicode decimal digit (general category Nd), or -1 for any other code point.
// This is the set Python's int() accepts, wider than ASCII.
int DecimalDigitValue(char32_t cp) noexcept;

const char* UnicodeVersion() noexcept;

}  // namespace split::core

#endif
