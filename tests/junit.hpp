#ifndef SPLIT_TESTS_JUNIT_HPP_
#define SPLIT_TESTS_JUNIT_HPP_

#include <string>
#include <vector>

namespace split_test {

// The outcome of one registered test case, as written to the JUnit report.
struct CaseResult {
    std::string name;
    double seconds = 0;
    // The captured failure text (one "file:line: message" per line); empty unless the case failed.
    std::string failure;
    bool skipped = false;
    std::string skip_message;
};

// `text` made safe for XML 1.0 element content and attribute values: the five markup characters are
// escaped, control characters and bytes that are not valid UTF-8 become '?'.
std::string EscapeXml(const std::string& text);

// A JUnit XML document with one <testcase classname=`suite`> per result and the totals on <testsuite>.
std::string FormatJunit(const std::string& suite, const std::vector<CaseResult>& results);

// Writes FormatJunit() to `path`. Returns false (and writes nothing useful) when the file cannot be opened.
bool WriteJunit(const std::string& path, const std::string& suite, const std::vector<CaseResult>& results);

}  // namespace split_test

#endif
