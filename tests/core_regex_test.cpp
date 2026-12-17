#include <chrono>
#include <string>

#include "check.hpp"
#include "core/error.hpp"
#include "core/regex.hpp"

using split::core::CompiledRegex;
using split::core::ParseError;

namespace {

bool Rejected(const char* pattern) {
    try {
        CompiledRegex re(pattern);
        return false;
    } catch (const ParseError&) {
        return true;
    }
}

}  // namespace

SPLIT_TEST(regex_search_lookaround_and_backreferences) {
    CHECK(CompiledRegex("^abc-[0-9]{3}$").IsMatch("abc-123"));
    CHECK(CompiledRegex("[0-9]+").IsMatch("abc 42 def"));
    const CompiledRegex lookahead("^(?=.*[0-9])[a-z0-9]+$");
    CHECK(lookahead.IsMatch("abc1"));
    CHECK(!lookahead.IsMatch("abc"));
    CHECK(CompiledRegex("(?<=@)example").IsMatch("user@example.com"));
    CHECK(CompiledRegex(R"((\w)\1)").IsMatch("hello"));
    CHECK(Rejected("(unclosed"));
}

SPLIT_TEST(regex_huge_back_reference_and_subroutine_call_are_errors) {
    for (const char* pattern :
         {R"((a)\999999999)", R"((a)\1000)", R"(\k<99999999999>)", R"(\k{1000})", "(?:x)\\k'12345'",
          R"(\g44444444444063#312)", R"(\g4444444444444)", R"(\g<1000>)", R"(\g{-0}\g1000)", R"(a\g0|a\g0?)",
          R"(\w$|#|$\g0?\g0?)", R"((a)\g1)", R"((?<n>a)\g<n>)"}) {
        CHECK(Rejected(pattern));
    }
}

SPLIT_TEST(regex_conditional_on_a_missing_group_is_an_error) {
    for (const char* pattern : {"(?(2)a)", "(?(2)a|b)", "(a)(?(3)b)", "(?(0)x)"}) {
        CHECK(Rejected(pattern));
    }
    const CompiledRegex ok(R"(^(a)?(?(1)b|c)$)");
    CHECK(ok.IsMatch("ab"));
    CHECK(ok.IsMatch("c"));
    CHECK(!ok.IsMatch("ac"));
}

SPLIT_TEST(regex_ordinary_back_references_still_compile) {
    CHECK(CompiledRegex(R"((a)(b)(c)(d)(e)(f)(g)(h)(i)(j)\10)").IsMatch("abcdefghijj"));
    CHECK(CompiledRegex(R"((?<n>a)\k<n>)").IsMatch("aa"));
    CHECK(CompiledRegex(R"(^\\1234$)").IsMatch("\\1234"));
    CHECK(CompiledRegex(R"(^a\\\\99999$)").IsMatch("a\\\\99999"));
}

SPLIT_TEST(regex_extended_comments_ignore_their_contents) {
    const std::string pattern = std::string("(?x)(a) # comment ) (?P<not-a-group> \\u12 \\g1 \xFF\n") + "(b)\\2";
    CHECK(CompiledRegex(pattern).IsMatch("abb"));
    CHECK(CompiledRegex("(?x)a# comment at end of pattern").IsMatch("a"));
    CHECK(CompiledRegex("(?xx)a # extended-more comment\n b").IsMatch("ab"));
    CHECK(CompiledRegex("(?x)a\\#b").IsMatch("a#b"));
    CHECK(CompiledRegex("(?x)[#]").IsMatch("#"));
    CHECK(CompiledRegex("(?x)a\\Q#literal\\E").IsMatch("a#literal"));
    CHECK(CompiledRegex("(?x)[[:alpha:]#]").IsMatch("#"));
    CHECK(CompiledRegex("(?x)[[:alpha:]#]").IsMatch("a"));
    CHECK(CompiledRegex("(?x)\\c#").IsMatch("c"));
    CHECK(!CompiledRegex("(?x)\\c#").IsMatch("`"));
    const CompiledRegex quoted_class("(?x)[a\\Q]#\\E]");
    CHECK(quoted_class.IsMatch("#"));
    CHECK(quoted_class.IsMatch("]"));
    CHECK(quoted_class.IsMatch("a"));
    CHECK(!quoted_class.IsMatch("b"));
    const CompiledRegex repeated_carets("(?x)[^^]# \\g1\n");
    CHECK(repeated_carets.IsMatch("a"));
    CHECK(!repeated_carets.IsMatch("^"));
    const CompiledRegex quoted_first("(?x)[\\Q]#\\E]# \\g1\n");
    CHECK(quoted_first.IsMatch("#"));
    CHECK(quoted_first.IsMatch("]"));
    const CompiledRegex escaped_first("(?x)[\\]#]# \\g1\n");
    CHECK(escaped_first.IsMatch("#"));
    CHECK(escaped_first.IsMatch("]"));
    const CompiledRegex escape_looking_quote("(?x)[\\Q\\x\\E]# \\g1\n");
    CHECK(escape_looking_quote.IsMatch("x"));
    CHECK(escape_looking_quote.IsMatch("\\"));
}

SPLIT_TEST(regex_extended_option_scope_is_preserved) {
    CHECK(CompiledRegex("(?x:a # comment\n b)c#literal").IsMatch("abc#literal"));
    CHECK(CompiledRegex("(?x)a(?-x:#)b").IsMatch("a#b"));
}

SPLIT_TEST(regex_catastrophic_pattern_does_not_hang) {
    const auto start = std::chrono::steady_clock::now();
    const CompiledRegex re(R"(^(a+)+\1$)");
    CHECK(!re.IsMatch(std::string(64, 'a') + "b"));
    const CompiledRegex nested("^(a|a)*$");
    const auto limited = nested.Match(std::string(5000, 'a') + "b");
    CHECK(!limited.matched);
    CHECK(limited.error != 0);
    CHECK(!nested.IsMatch(std::string(5000, 'a') + "b"));
    const auto ordinary_miss = nested.Match("bbb");
    CHECK(!ordinary_miss.matched);
    CHECK_EQ(ordinary_miss.error, 0);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    CHECK(elapsed < std::chrono::seconds(5));
}

// Rust reference: `$` matches only at the very end of the text. Python's re would also match
// "abc\n"; that is a known difference recorded in the spec, not a target.
SPLIT_TEST(regex_dollar_matches_end_of_text_like_rust) {
    const CompiledRegex re("^abc$");
    CHECK(re.IsMatch("abc"));
    CHECK(!re.IsMatch("abc\n"));
    CHECK(!re.IsMatch("abc\n\n"));
    CHECK(!re.IsMatch("abc\nx"));
}

// Rust (fancy-regex) `\Z`: end of text, or before any run of trailing newlines.
SPLIT_TEST(regex_backslash_z_matches_before_trailing_newlines_like_rust) {
    const CompiledRegex end(R"(^abc\Z)");
    CHECK(end.IsMatch("abc"));
    CHECK(end.IsMatch("abc\n"));
    CHECK(end.IsMatch("abc\n\n"));
    CHECK(!end.IsMatch("abc\nx"));
    CHECK(CompiledRegex(R"(^a\\Z$)").IsMatch("a\\Z"));
    CHECK(CompiledRegex(R"(^abc\z)").IsMatch("abc"));
    CHECK(!CompiledRegex(R"(^abc\z)").IsMatch("abc\n"));
}

SPLIT_TEST(regex_unicode_classes_and_invalid_utf8_subject) {
    CHECK(CompiledRegex(R"(^\d+$)").IsMatch("\xd9\xa3\xd9\xa4"));
    CHECK(CompiledRegex(R"(^\w+$)").IsMatch("caf\xc3\xa9"));
    CHECK(!CompiledRegex("^ok$").IsMatch(std::string("\xff\xfe", 2)));
    CHECK(CompiledRegex("ok").IsMatch(std::string("\xff ok", 4)));
}

// Python's `re`, JavaScript and Rust accept `\uXXXX` and `\UXXXXXXXX`; PCRE2 spells them `\x{...}`.
SPLIT_TEST(regex_unicode_escapes_are_accepted_as_in_python) {
    CHECK(CompiledRegex(R"(^\u00e9$)").IsMatch("\xc3\xa9"));
    CHECK(CompiledRegex(R"(^[\u4e00-\u9fa5]+$)").IsMatch("\xe4\xb8\x80\xe6\x97\xa5"));
    CHECK(!CompiledRegex(R"(^[\u4e00-\u9fa5]+$)").IsMatch("abc"));
    CHECK(CompiledRegex(R"(^\U0001F600$)").IsMatch("\xf0\x9f\x98\x80"));
    // An escaped backslash is text, not the start of an escape.
    CHECK(CompiledRegex(R"(^\\u00e9$)").IsMatch("\\u00e9"));
    // Too few digits, or a surrogate, is still an invalid pattern.
    CHECK(Rejected(R"(\u12)"));
    CHECK(Rejected(R"(\ud800)"));
    CHECK(Rejected(R"(\U00110000)"));
}

// A back reference may name group 999 and no higher; the pattern needs that many groups to be valid.
SPLIT_TEST(regex_back_reference_limit_is_999_groups) {
    std::string groups;
    for (int i = 0; i < 1000; ++i) groups += "(a)";
    const std::string at_limit = groups.substr(0, 999 * 3) + "\\999";
    CHECK(!Rejected(at_limit.c_str()));
    CHECK(CompiledRegex(at_limit).IsMatch(std::string(1000, 'a')));
    const std::string over_limit = groups + "\\1000";
    CHECK(Rejected(over_limit.c_str()));
    CHECK(Rejected(R"((a)\k<-1000>)"));
    CHECK(Rejected(R"((a)\k+1000)"));
    // an escaped backslash followed by digits is text
    CHECK(CompiledRegex(R"(\\1234)").IsMatch("\\1234"));
}
