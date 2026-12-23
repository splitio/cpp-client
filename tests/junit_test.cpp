// The JUnit XML writer behind `split_tests --junit=<path>`.

#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "check.hpp"
#include "junit.hpp"

using split_test::CaseResult;

namespace {

bool Contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

std::size_t Count(const std::string& text, const std::string& part) {
    std::size_t count = 0;
    for (auto at = text.find(part); at != std::string::npos; at = text.find(part, at + part.size())) ++count;
    return count;
}

CaseResult Passed(const std::string& name, double seconds) {
    CaseResult result;
    result.name = name;
    result.seconds = seconds;
    return result;
}

}  // namespace

SPLIT_TEST(junit_escapes_markup_in_names_and_messages) {
    CHECK_EQ(split_test::EscapeXml("a<b>&\"c\"'d'"), std::string("a&lt;b&gt;&amp;&quot;c&quot;&apos;d&apos;"));
    CHECK_EQ(split_test::EscapeXml("tab\tnewline\ncr\r"), std::string("tab\tnewline\ncr\r"));
}

SPLIT_TEST(junit_replaces_characters_xml_cannot_hold) {
    CHECK_EQ(split_test::EscapeXml(std::string("a\x01"
                                               "b\x1f"
                                               "c",
                                               5)),
             std::string("a?b?c"));
    // Valid multi-byte UTF-8 survives; stray, truncated, overlong and surrogate bytes do not.
    CHECK_EQ(split_test::EscapeXml("caf\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x98\x80"),
             std::string("caf\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x98\x80"));
    CHECK_EQ(split_test::EscapeXml("\xFF"), std::string("?"));
    CHECK_EQ(split_test::EscapeXml("\xC3"), std::string("?"));
    CHECK_EQ(split_test::EscapeXml("\xC0\x80"), std::string("??"));
    CHECK_EQ(split_test::EscapeXml("\xED\xA0\x80"), std::string("???"));
    // Well-formed UTF-8 can still encode a scalar XML 1.0 cannot contain.
    CHECK_EQ(split_test::EscapeXml("a\xEF\xBF\xBE"
                                   "b\xEF\xBF\xBF"),
             std::string("a?b?"));
    // Other Unicode noncharacters are valid XML 1.0 characters and must survive.
    CHECK_EQ(split_test::EscapeXml("\xF0\x9F\xBF\xBE"), std::string("\xF0\x9F\xBF\xBE"));
    CHECK_EQ(split_test::EscapeXml("\xEF\xB7\x90"), std::string("\xEF\xB7\x90"));
}

SPLIT_TEST(junit_lists_every_case_with_its_name_class_and_time) {
    const std::string xml = split_test::FormatJunit("suite", {Passed("first", 0.5), Passed("second", 1.25)});
    CHECK(Contains(xml, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"));
    CHECK(Contains(xml, "<testcase classname=\"suite\" name=\"first\" time=\"0.500000\"/>"));
    CHECK(Contains(xml, "<testcase classname=\"suite\" name=\"second\" time=\"1.250000\"/>"));
    CHECK(Contains(
        xml, "<testsuite name=\"suite\" tests=\"2\" failures=\"0\" errors=\"0\" skipped=\"0\" time=\"1.750000\">"));
    CHECK_EQ(Count(xml, "<testcase "), static_cast<std::size_t>(2));
}

SPLIT_TEST(junit_reports_a_failure_with_its_text) {
    CaseResult failed = Passed("broken<case>", 0.1);
    failed.failure = "tests/x.cpp:12: a == b: got 1 & \"2\"\ntests/x.cpp:13: second\n";
    const std::string xml = split_test::FormatJunit("suite", {Passed("fine", 0), failed});
    CHECK(Contains(xml, "name=\"broken&lt;case&gt;\""));
    CHECK(Contains(xml, "<failure message=\"tests/x.cpp:12: a == b: got 1 &amp; &quot;2&quot;\">"));
    CHECK(Contains(xml, "tests/x.cpp:13: second\n</failure>"));
    CHECK(Contains(xml, "tests=\"2\" failures=\"1\" errors=\"0\" skipped=\"0\""));
    CHECK_EQ(Count(xml, "<failure "), static_cast<std::size_t>(1));
}

SPLIT_TEST(junit_reports_a_skip_with_its_reason) {
    CaseResult skipped = Passed("needs_fixture", 0);
    skipped.skipped = true;
    skipped.skip_message = "SPLIT_X not set";
    const std::string xml = split_test::FormatJunit("suite", {skipped});
    CHECK(Contains(xml, "<skipped message=\"SPLIT_X not set\"/>"));
    CHECK(Contains(xml, "tests=\"1\" failures=\"0\" errors=\"0\" skipped=\"1\""));
}

SPLIT_TEST(junit_totals_count_each_outcome_once) {
    CaseResult failed = Passed("f", 0);
    failed.failure = "x.cpp:1: no\n";
    CaseResult skipped = Passed("s", 0);
    skipped.skipped = true;
    const std::string xml = split_test::FormatJunit("suite", {Passed("a", 0), failed, skipped, Passed("b", 0)});
    CHECK(Contains(xml, "tests=\"4\" failures=\"1\" errors=\"0\" skipped=\"1\""));
    CHECK_EQ(Count(xml, "<testcase "), static_cast<std::size_t>(4));
    const std::string empty = split_test::FormatJunit("suite", {});
    CHECK(Contains(empty, "tests=\"0\" failures=\"0\" errors=\"0\" skipped=\"0\""));
}

SPLIT_TEST(junit_writes_the_document_to_a_file) {
    const std::string path =
        (std::filesystem::temp_directory_path() /
         ("split-junit-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".xml"))
            .string();
    CHECK(split_test::WriteJunit(path, "suite", {Passed("only", 0.25)}));
    std::ifstream in(path);
    std::stringstream text;
    text << in.rdbuf();
    in.close();
    CHECK_EQ(text.str(), split_test::FormatJunit("suite", {Passed("only", 0.25)}));
    std::filesystem::remove(path);
    CHECK(!split_test::WriteJunit("/nonexistent-directory/junit.xml", "suite", {}));
}
