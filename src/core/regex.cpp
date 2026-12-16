#include "core/regex.hpp"

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>

#include <optional>
#include <vector>

#include "core/error.hpp"

namespace split::core {

namespace {

// The highest group number a back reference may name, as in the Rust SDK.
constexpr std::uint64_t kMaxBackreference = 999;

// What is wrong with a pattern this SDK rejects before PCRE2 sees it, if anything. `\g` is a
// subroutine call or relative reference that Python's re does not have; Rust rejects it too.
// A back reference to a group above kMaxBackreference is rejected. An escaped backslash is
// skipped, so `\\1234` is text, not a back reference.
std::optional<std::string> UnsupportedConstruct(std::string_view pattern) {
    std::size_t i = 0;
    while (i < pattern.size()) {
        if (pattern[i] != '\\') {
            ++i;
            continue;
        }
        ++i;
        if (i >= pattern.size()) {
            break;
        }
        const char next = pattern[i];
        if (next == 'g') {
            return std::string("subroutine calls (`\\g`) are not supported");
        }
        if (next == 'k') {
            ++i;
            if (i < pattern.size() && (pattern[i] == '<' || pattern[i] == '{' || pattern[i] == '\'')) {
                ++i;
            }
            if (i < pattern.size() && (pattern[i] == '-' || pattern[i] == '+')) {
                ++i;
            }
        }
        const std::size_t start = i;
        std::uint64_t value = 0;
        while (i < pattern.size() && pattern[i] >= '0' && pattern[i] <= '9') {
            if (value <= kMaxBackreference) {
                value = value * 10 + static_cast<std::uint64_t>(pattern[i] - '0');
            }
            ++i;
        }
        if (i > start && value > kMaxBackreference) {
            return "back reference to a group number above " + std::to_string(kMaxBackreference);
        }
        if (i == start) {
            ++i;
        }
    }
    return std::nullopt;
}

bool IsHex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

// The length of a `\uXXXX` or `\UXXXXXXXX` escape starting at pattern[i] (the letter after the backslash),
// or 0 when the digits are missing.
std::size_t UnicodeEscapeDigits(std::string_view pattern, std::size_t i) {
    const std::size_t want = pattern[i] == 'u' ? 4 : 8;
    if (i + want >= pattern.size()) {
        return 0;
    }
    for (std::size_t k = 1; k <= want; ++k) {
        if (!IsHex(pattern[i + k])) {
            return 0;
        }
    }
    return want;
}

// PCRE2 validates bytes and ToPcre2 inspects escapes before PCRE2 sees the pattern. Remove x-mode
// comments first so their contents cannot be mistaken for syntax. Option scopes, character classes, quoted
// literals and escaped '#' retain PCRE2's meaning; comment bytes become spaces and newlines stay in place.
bool ConsumeCharacterClass(std::string_view pattern, std::size_t& i, bool& in_class, bool& class_can_close) {
    const char c = pattern[i];
    if (in_class) {
        // POSIX classes, collating symbols and equivalence classes have their own closing bracket.
        if (c == '[' && i + 1 < pattern.size() &&
            (pattern[i + 1] == ':' || pattern[i + 1] == '.' || pattern[i + 1] == '=')) {
            const char marker = pattern[i + 1];
            const auto end = pattern.find(std::string(1, marker) + "]", i + 2);
            if (end != std::string_view::npos) {
                i = end + 2;
                class_can_close = true;
                return true;
            }
        }
        if (c == ']' && class_can_close) {
            in_class = false;
        } else if (c != '^' || class_can_close || (i > 0 && pattern[i - 1] == '^')) {
            // Only the first leading caret negates the class; later carets are data.
            class_can_close = true;
        }
        ++i;
        return true;
    }
    if (c != '[') return false;
    in_class = true;
    class_can_close = false;
    ++i;
    return true;
}

struct OptionGroup {
    std::size_t end;
    bool valid = false;
    bool set_x = false;
    bool unset_x = false;
};

OptionGroup ReadOptionGroup(std::string_view pattern, std::size_t i) {
    OptionGroup group{i + 2};
    if (pattern[i] != '(' || i + 2 >= pattern.size() || pattern[i + 1] != '?') return group;
    bool unset = false;
    bool saw_option = false;
    for (; group.end < pattern.size() && pattern[group.end] != ')' && pattern[group.end] != ':'; ++group.end) {
        const char option = pattern[group.end];
        if (option == '-') {
            unset = true;
        } else if (std::string_view("aADJPSTWijmnsUxr").find(option) != std::string_view::npos) {
            saw_option = true;
            if (option == 'x') (unset ? group.unset_x : group.set_x) = true;
        } else {
            return group;
        }
    }
    group.valid = saw_option && group.end < pattern.size();
    return group;
}

bool ConsumeOptionGroup(std::string_view pattern, std::size_t& i, bool& extended, std::vector<bool>& option_stack) {
    const auto group = ReadOptionGroup(pattern, i);
    if (!group.valid) return false;
    if (pattern[group.end] == ':') option_stack.push_back(extended);
    if (group.unset_x) extended = false;
    if (group.set_x) extended = true;
    i = group.end + 1;
    return true;
}

bool ConsumeEscape(std::string_view pattern, std::size_t& i, bool in_class, bool& class_can_close, bool& quoted) {
    if (pattern[i] != '\\' || i + 1 >= pattern.size()) return false;
    const char next = pattern[i + 1];
    // Inside \Q...\E only the closing delimiter is an escape; every other byte is quoted content.
    if (quoted && next != 'E') return false;
    // An escaped item is class data. Quote delimiters are not; quoted content is handled below.
    if (in_class && !quoted && next != 'Q') class_can_close = true;
    if (next == 'Q') quoted = true;
    if (next == 'E' && quoted) quoted = false;
    // PCRE2's control escape consumes its operand, which may itself be '#' in extended mode.
    i += next == 'c' && i + 2 < pattern.size() ? 3 : 2;
    return true;
}

bool ConsumeExtendedComment(std::string_view pattern, std::string& out, std::size_t& i, bool extended) {
    if (!extended || pattern[i] != '#') return false;
    while (i < pattern.size() && pattern[i] != '\n' && pattern[i] != '\r') out[i++] = ' ';
    return true;
}

bool ConsumeGroupComment(std::string_view pattern, std::size_t& i) {
    if (pattern[i] != '(' || i + 2 >= pattern.size() || pattern.substr(i + 1, 2) != "?#") return false;
    const auto end = pattern.find(')', i + 3);
    i = end == std::string_view::npos ? pattern.size() : end + 1;
    return true;
}

bool ConsumeParenthesis(std::string_view pattern, std::size_t& i, bool& extended, std::vector<bool>& option_stack) {
    if (ConsumeOptionGroup(pattern, i, extended, option_stack)) return true;
    if (pattern[i] == '(') option_stack.push_back(extended);
    if (pattern[i] == ')' && !option_stack.empty()) {
        extended = option_stack.back();
        option_stack.pop_back();
    }
    if (pattern[i] != '(' && pattern[i] != ')') return false;
    ++i;
    return true;
}

std::string StripExtendedComments(std::string_view pattern) {
    std::string out(pattern);
    bool extended = false;
    bool in_class = false;
    bool class_can_close = false;
    bool quoted = false;
    std::vector<bool> option_stack;
    for (std::size_t i = 0; i < pattern.size();) {
        if (ConsumeEscape(pattern, i, in_class, class_can_close, quoted)) continue;
        if (quoted) {
            if (in_class) class_can_close = true;
            ++i;
            continue;
        }
        if (ConsumeCharacterClass(pattern, i, in_class, class_can_close)) continue;
        if (ConsumeExtendedComment(pattern, out, i, extended)) continue;
        if (ConsumeGroupComment(pattern, i)) continue;
        if (ConsumeParenthesis(pattern, i, extended, option_stack)) continue;
        ++i;
    }
    return out;
}

// Rewrites what PCRE2 spells differently from the dialect the other SDKs accept:
//  - Rust's fancy-regex `\Z` matches at the end of the text or before any run of trailing newlines.
//    PCRE2's `\Z` allows only one final newline, so `\Z` becomes the equivalent lookahead.
//  - Python, JavaScript and Rust write a code point as `\uXXXX` or `\UXXXXXXXX`; PCRE2 writes `\x{...}`.
//    Anything else after `\u` or `\U` is left for PCRE2 to reject.
// An escaped backslash is copied as is.
std::string ToPcre2(std::string_view pattern) {
    std::string out;
    out.reserve(pattern.size());
    for (std::size_t i = 0; i < pattern.size(); ++i) {
        if (pattern[i] == '\\' && i + 1 < pattern.size()) {
            const char next = pattern[i + 1];
            const std::size_t digits = (next == 'u' || next == 'U') ? UnicodeEscapeDigits(pattern, i + 1) : 0;
            if (next == 'Z') {
                out += "(?=\\n*\\z)";
            } else if (digits > 0) {
                out += "\\x{";
                out.append(pattern.substr(i + 2, digits));
                out += "}";
                i += digits;
            } else {
                out.push_back('\\');
                out.push_back(pattern[i + 1]);
            }
            ++i;
        } else {
            out.push_back(pattern[i]);
        }
    }
    return out;
}

}  // namespace

struct CompiledRegex::Impl {
    pcre2_code* code = nullptr;
    pcre2_match_context* context = nullptr;

    Impl() = default;
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    ~Impl() {
        pcre2_match_context_free(context);
        pcre2_code_free(code);
    }
};

CompiledRegex::CompiledRegex(std::string_view pattern) : pattern_(pattern) {
    const std::string uncommented = StripExtendedComments(pattern_);
    if (auto reason = UnsupportedConstruct(uncommented)) {
        throw ParseError("invalid regex \"" + pattern_ + "\": " + *reason);
    }
    auto impl = std::make_shared<Impl>();
    int error = 0;
    PCRE2_SIZE offset = 0;
    const std::string translated = ToPcre2(uncommented);
    impl->code =
        pcre2_compile(reinterpret_cast<PCRE2_SPTR>(translated.data()), translated.size(),
                      PCRE2_UTF | PCRE2_UCP | PCRE2_MATCH_INVALID_UTF | PCRE2_DOLLAR_ENDONLY, &error, &offset, nullptr);
    if (impl->code == nullptr) {
        PCRE2_UCHAR message[256];
        pcre2_get_error_message(error, message, sizeof(message));
        throw ParseError("invalid regex \"" + pattern_ + "\": " + reinterpret_cast<const char*>(message));
    }
    impl->context = pcre2_match_context_create(nullptr);
    if (impl->context == nullptr) {
        throw ParseError("invalid regex \"" + pattern_ + "\": out of memory");
    }
    pcre2_set_match_limit(impl->context, kMatchLimit);
    pcre2_set_depth_limit(impl->context, kDepthLimit);
    pcre2_set_heap_limit(impl->context, kHeapLimitKib);
    impl_ = std::move(impl);
}

CompiledRegex::MatchResult CompiledRegex::Match(std::string_view text) const noexcept {
    pcre2_match_data* data = pcre2_match_data_create_from_pattern(impl_->code, nullptr);
    if (data == nullptr) {
        return {false, PCRE2_ERROR_NOMEMORY};
    }
    const int rc =
        pcre2_match(impl_->code, reinterpret_cast<PCRE2_SPTR>(text.data()), text.size(), 0, 0, data, impl_->context);
    pcre2_match_data_free(data);
    if (rc >= 0) return {true, 0};
    if (rc == PCRE2_ERROR_NOMATCH) return {false, 0};
    return {false, rc};
}

bool CompiledRegex::IsMatch(std::string_view text) const noexcept { return Match(text).matched; }

}  // namespace split::core
