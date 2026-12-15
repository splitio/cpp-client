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

SPLIT_TEST(semver_rejects_non_ascii_numeric_pre_release) {
    // "\u0663" is ARABIC-INDIC DIGIT THREE: numeric in Unicode, not an ASCII digit.
    CHECK(!Semver::Parse("1.2.3-\xd9\xa3"));
    CHECK(!Semver::Parse("1.2.3-\xc2\xb2"));
    CHECK(Semver::Parse("1.2.3-a\xd9\xa3").has_value());
}
