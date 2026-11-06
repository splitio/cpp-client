#include <cstdlib>
#include <exception>
#include <iostream>
#include <set>

#include "check.hpp"

namespace split_test {

namespace {
int failures = 0;
std::set<std::string> skipped_for;
std::set<std::string> consulted;

std::set<std::string> RequiredFixtures() {
    std::set<std::string> out;
    const char* raw = std::getenv("SPLIT_TEST_REQUIRE_FIXTURES");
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
    const char* value = std::getenv(env);
    return value != nullptr && *value != '\0' ? value : nullptr;
}

void RecordSkip(const char* env, const char* file, int line) {
    if (RequiredFixtures().count(env) > 0) {
        RecordFailure(file, line, std::string("required fixture ") + env + " is not set");
    } else {
        skipped_for.insert(env);
    }
}

std::vector<Case>& Registry() {
    static std::vector<Case> cases;
    return cases;
}

void RecordFailure(const char* file, int line, const std::string& message) {
    std::cerr << "  " << file << ":" << line << ": " << message << "\n";
    ++failures;
}

}  // namespace split_test

int main(int argc, char** argv) {
    const char* only = argc > 1 ? argv[1] : nullptr;
    const auto required = split_test::RequiredFixtures();
    bool fixtures_ok = true;
    for (const auto& name : required) {
        const char* value = std::getenv(name.c_str());
        if (value == nullptr || *value == '\0') {
            std::cerr << "FAIL required fixture " << name << " is not set\n";
            fixtures_ok = false;
        }
    }
    int failed_cases = 0;
    int skipped_cases = 0;
    int ran = 0;
    for (const auto& c : split_test::Registry()) {
        if (only != nullptr && std::string(c.name).find(only) == std::string::npos) {
            continue;
        }
        const int before = split_test::failures;
        split_test::skipped_for.clear();
        try {
            c.fn();
        } catch (const std::exception& e) {
            split_test::RecordFailure(__FILE__, __LINE__, std::string("uncaught exception: ") + e.what());
        } catch (...) {
            split_test::RecordFailure(__FILE__, __LINE__, "uncaught exception");
        }
        ++ran;
        if (split_test::failures != before) {
            std::cerr << "FAIL " << c.name << "\n";
            ++failed_cases;
        } else if (!split_test::skipped_for.empty()) {
            std::string names;
            for (const auto& n : split_test::skipped_for) names += (names.empty() ? "" : ", ") + n;
            std::cout << "skip " << c.name << ": " << names << " not set\n";
            ++skipped_cases;
        } else {
            std::cout << "ok   " << c.name << "\n";
        }
    }
    for (const auto& name : required) {
        if (split_test::consulted.count(name) == 0) {
            std::cerr << "FAIL required fixture " << name << " was not used by any test that ran\n";
            fixtures_ok = false;
        }
    }
    std::cout << ran << " tests, " << failed_cases << " failed";
    if (skipped_cases > 0) std::cout << ", " << skipped_cases << " skipped";
    std::cout << "\n";
    return failed_cases == 0 && fixtures_ok && ran > 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
