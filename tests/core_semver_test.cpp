#include <string>

#include "check.hpp"
#include "core/semver.hpp"

using split::core::Semver;

namespace {

Semver MakeV(const char* s) {
    auto parsed = Semver::Parse(s);
    CHECK(parsed.has_value());
    return parsed ? *parsed : *Semver::Parse("0.0.0");
}

}  // namespace

SPLIT_TEST(semver_parses_and_normalizes) {
    CHECK_EQ(MakeV("01.2.3-rc.01+b").version(), std::string("1.2.3-rc.1+b"));
    CHECK_EQ(MakeV("1. 2.3").version(), std::string("1.2.3"));
    CHECK(!Semver::Parse("1.2"));
    CHECK(!Semver::Parse("1.2.3-"));
    CHECK(!Semver::Parse("1.2.3+"));
    CHECK(!Semver::Parse("not-a-version"));
    CHECK(!Semver::Parse("-1.2.3"));
    CHECK(!Semver::Parse(""));
}

SPLIT_TEST(semver_compares_like_python) {
    CHECK_EQ(MakeV("2.0.0-rc.10").Compare(MakeV("2.0.0-rc.2")), 1);
    CHECK_EQ(MakeV("2.0.0-beta").Compare(MakeV("2.0.0-rc.1")), -1);
    CHECK_EQ(MakeV("2.0.0").Compare(MakeV("2.0.0-rc.1")), 1);
    CHECK_EQ(MakeV("1.2.3+a").Compare(MakeV("1.2.3+b")), 0);
    CHECK_EQ(MakeV("1.0.0-alpha").Compare(MakeV("1.0.0-alpha.1")), -1);
    CHECK_EQ(MakeV("10.0.0").Compare(MakeV("9.0.0")), 1);
}

// Python parses a pre-release part with `str(int(part))` when part.isnumeric(): a Unicode decimal digit
// is read as its value, and a numeric character int() cannot read makes the whole version invalid.
// Found by differential testing against the Python SDK.
SPLIT_TEST(semver_reads_unicode_decimal_digits_like_python) {
    // U+0663 ARABIC-INDIC DIGIT THREE, U+FF11 FULLWIDTH DIGIT ONE.
    CHECK_EQ(MakeV("1.2.3-\xd9\xa3").version(), std::string("1.2.3-3"));
    CHECK_EQ(MakeV("1.2.3-rc.\xef\xbc\x91\xef\xbc\x90").version(), std::string("1.2.3-rc.10"));
    CHECK_EQ(MakeV("\xd9\xa1.\xd9\xa2.\xd9\xa3").version(), std::string("1.2.3"));
    CHECK_EQ(MakeV("1.2.3-\xd9\xa3").Compare(MakeV("1.2.3-3")), 0);
    CHECK_EQ(MakeV("1.2.3-\xd9\xa3\xd9\xa0").Compare(MakeV("1.2.3-4")), 1);
    CHECK(Semver::Parse("1.2.3-a\xd9\xa3").has_value());
}

SPLIT_TEST(semver_rejects_numeric_pre_release_that_python_int_cannot_read) {
    // U+00B2 SUPERSCRIPT TWO and U+4E00 CJK ONE are numeric to isnumeric() but not decimal digits.
    CHECK(!Semver::Parse("1.2.3-\xc2\xb2"));
    CHECK(!Semver::Parse("1.2.3-\xe4\xb8\x80"));
    CHECK(!Semver::Parse("1.2.3-rc.\xe2\x85\xa0"));
    CHECK(Semver::Parse("1.2.3-\xe4\xb8\x80x").has_value());
}

SPLIT_TEST(semver_pre_release_order_follows_the_reference_rules) {
    // a version with a pre-release sorts before the release, and the result is exactly -1 or 1
    CHECK_EQ(MakeV("1.0.0-alpha").Compare(MakeV("1.0.0")), -1);
    CHECK_EQ(MakeV("1.0.0").Compare(MakeV("1.0.0-alpha")), 1);
    // a shorter list of identifiers sorts first when the shared ones are equal
    CHECK_EQ(MakeV("1.0.0-alpha").Compare(MakeV("1.0.0-alpha.1")), -1);
    CHECK_EQ(MakeV("1.0.0-alpha.1").Compare(MakeV("1.0.0-alpha")), 1);
    CHECK_EQ(MakeV("1.0.0-alpha.1").Compare(MakeV("1.0.0-alpha.1")), 0);
    // two numbers compare as numbers, anything else as text
    CHECK_EQ(MakeV("1.0.0-9").Compare(MakeV("1.0.0-10")), -1);
    CHECK_EQ(MakeV("1.0.0-a9").Compare(MakeV("1.0.0-a10")), 1);
    CHECK_EQ(MakeV("1.0.0-1").Compare(MakeV("1.0.0-a")), -1);
    CHECK_EQ(MakeV("1.0.0-a").Compare(MakeV("1.0.0-1")), 1);
    CHECK_EQ(MakeV("1.0.0-alpha").Compare(MakeV("1.0.0-beta")), -1);
    CHECK_EQ(MakeV("1.0.0-beta").Compare(MakeV("1.0.0-alpha")), 1);
}
