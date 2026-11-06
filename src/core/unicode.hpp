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

// Rust char::IsNumeric (general categories Nd, Nl and No).
bool IsNumeric(char32_t cp) noexcept;

const char* UnicodeVersion() noexcept;

}  // namespace split::core

#endif
