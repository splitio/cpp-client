#include <chrono>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <mutex>
#include <set>

#include "check.hpp"
#include "junit.hpp"
#include "runtime/environment.hpp"

namespace split_test {

namespace {
int failures = 0;
// The text of the failures the running case has recorded so far, for the JUnit report.
std::string case_failures;
std::mutex case_failures_mutex;  // CHECK may run on a thread the case started
std::set<std::string> skipped_for;
std::string skip_reason;
std::set<std::string> consulted;

std::set<std::string> RequiredFixtures() {
    std::set<std::string> out;
    const char* raw = split::runtime::GetEnv("SPLIT_TEST_REQUIRE_FIXTURES");
    if (raw == nullptr) return out;
    const std::string text(raw);
    std::size_t start = 0;
    while (start <= text.size()) {
        auto comma = text.find(',', start);
        if (comma == std::string::npos) comma = text.size();
        std::string name = text.substr(start, comma - start);
        name.erase(0, name.find_first_not_of(" \t"));
        name.erase(name.find_last_not_of(" \t") + 1);
        if (!name.empty()) out.insert(name);
        start = comma + 1;
    }
    return out;
}
}  // namespace

const char* Fixture(const char* env) {
    consulted.insert(env);
    const char* value = split::runtime::GetEnv(env);
    return value != nullptr && *value != '\0' ? value : nullptr;
}

void RecordSkip(const char* env, const char* file, int line) {
    if (RequiredFixtures().count(env) > 0) {
        RecordFailure(file, line, std::string("required fixture ") + env + " is not set");
    } else {
        skipped_for.insert(env);
    }
}

void RecordSkipReason(const char* reason) { skip_reason = reason; }

std::vector<Case>& Registry() {
    static std::vector<Case> cases;
    return cases;
}

void RecordFailure(const char* file, int line, const std::string& message) {
    std::cerr << "  " << file << ":" << line << ": " << message << "\n";
    const std::lock_guard<std::mutex> lock(case_failures_mutex);
    case_failures += std::string(file) + ":" + std::to_string(line) + ": " + message + "\n";
    ++failures;
}

}  // namespace split_test

namespace {

struct Options {
    bool has_filter = false;
    std::vector<std::string> filters;
    std::string junit_path;
};

constexpr char kJunitFlag[] = "--junit=";
constexpr char kSuiteName[] = "split_tests";

// `--junit=<path>` (or SPLIT_TEST_JUNIT; the flag wins) asks for a JUnit XML report. The first other
// argument is an optional filter: run the tests whose name contains it. Several filters may be
// separated by commas.
Options ParseOptions(int argc, char** argv) {
    Options options;
    const char* env = split::runtime::GetEnv("SPLIT_TEST_JUNIT");
    if (env != nullptr) options.junit_path = env;
    std::string filter;
    for (int i = 1; i < argc; ++i) {
        const std::string arg(argv[i]);
        if (arg.rfind(kJunitFlag, 0) == 0) {
            options.junit_path = arg.substr(sizeof kJunitFlag - 1);
        } else if (!options.has_filter) {
            options.has_filter = true;
            filter = arg;
        }
    }
    for (std::size_t start = 0; start <= filter.size();) {
        const std::size_t comma = filter.find(',', start);
        const std::size_t end = comma == std::string::npos ? filter.size() : comma;
        if (end > start) options.filters.push_back(filter.substr(start, end - start));
        start = end + 1;
    }
    return options;
}

bool Wanted(const Options& options, const split_test::Case& c) {
    if (!options.has_filter) return true;
    for (const auto& f : options.filters) {
        if (std::string(c.name).find(f) != std::string::npos) return true;
    }
    return false;
}

// Why the running case was skipped ("" when it was not).
std::string SkipMessage() {
    if (!split_test::skip_reason.empty()) return split_test::skip_reason;
    std::string names;
    for (const auto& n : split_test::skipped_for) names += (names.empty() ? "" : ", ") + n;
    return names.empty() ? names : names + " not set";
}

// Runs one case, prints its line of the report and returns its outcome.
split_test::CaseResult RunCase(const split_test::Case& c) {
    const int before = split_test::failures;
    split_test::skipped_for.clear();
    split_test::skip_reason.clear();
    {
        const std::lock_guard<std::mutex> lock(split_test::case_failures_mutex);
        split_test::case_failures.clear();
    }
    const auto started = std::chrono::steady_clock::now();
    try {
        c.fn();
    } catch (const std::exception& e) {
        split_test::RecordFailure(__FILE__, __LINE__, std::string("uncaught exception: ") + e.what());
    } catch (...) {
        split_test::RecordFailure(__FILE__, __LINE__, "uncaught exception");
    }
    split_test::CaseResult result;
    result.name = c.name;
    result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    if (split_test::failures != before) {
        std::cerr << "FAIL " << c.name << "\n";
        const std::lock_guard<std::mutex> lock(split_test::case_failures_mutex);
        result.failure = split_test::case_failures;
    } else if (const std::string skip = SkipMessage(); !skip.empty()) {
        std::cout << "skip " << c.name << ": " << skip << "\n";
        result.skipped = true;
        result.skip_message = skip;
    } else {
        std::cout << "ok   " << c.name << "\n";
    }
    return result;
}

// Checks SPLIT_TEST_REQUIRE_FIXTURES before the run; returns the problems found, one per line.
std::string MissingFixtures(const std::set<std::string>& required) {
    std::string problems;
    for (const auto& name : required) {
        const char* value = split::runtime::GetEnv(name.c_str());
        if (value == nullptr || *value == '\0') {
            std::cerr << "FAIL required fixture " << name << " is not set\n";
            problems += "required fixture " + name + " is not set\n";
        }
    }
    return problems;
}

// Checks, after the run, that every required fixture was consulted; returns the problems found.
std::string UnusedFixtures(const std::set<std::string>& required) {
    std::string problems;
    for (const auto& name : required) {
        if (split_test::consulted.count(name) == 0) {
            std::cerr << "FAIL required fixture " << name << " was not used by any test that ran\n";
            problems += "required fixture " + name + " was not used by any test that ran\n";
        }
    }
    return problems;
}

// Writes the JUnit report when one was asked for. A failed fixture requirement is not a case, but it fails
// the run, so it is reported as a case of its own. A crash, a deadlock-watchdog exit or a timeout ends the
// process before this point and leaves no report.
bool WriteReport(const Options& options, std::vector<split_test::CaseResult> results, const std::string& fixtures) {
    if (options.junit_path.empty()) return true;
    if (!fixtures.empty()) {
        split_test::CaseResult fixture_result;
        fixture_result.name = "required_fixtures";
        fixture_result.failure = fixtures;
        results.push_back(fixture_result);
    }
    if (!split_test::WriteJunit(options.junit_path, kSuiteName, results)) {
        std::cerr << "cannot write the JUnit report " << options.junit_path << "\n";
        return false;
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    const Options options = ParseOptions(argc, argv);
    const auto required = split_test::RequiredFixtures();
    std::string fixture_problems = MissingFixtures(required);
    std::vector<split_test::CaseResult> results;
    int failed_cases = 0;
    int skipped_cases = 0;
    for (const auto& c : split_test::Registry()) {
        if (!Wanted(options, c)) continue;
        results.push_back(RunCase(c));
        failed_cases += results.back().failure.empty() ? 0 : 1;
        skipped_cases += results.back().skipped ? 1 : 0;
    }
    fixture_problems += UnusedFixtures(required);
    const std::size_t ran = results.size();
    std::cout << ran << " tests, " << failed_cases << " failed";
    if (skipped_cases > 0) std::cout << ", " << skipped_cases << " skipped";
    std::cout << "\n";
    const bool report_written = WriteReport(options, std::move(results), fixture_problems);
    return failed_cases == 0 && fixture_problems.empty() && ran > 0 && report_written ? EXIT_SUCCESS : EXIT_FAILURE;
}
