// Runs the shared conformance suite (rust-client/conformance) against the C++ SDK.
//
// Usage: split_conformance <conformance dir> [--verbose] [--only SUBSTRING] [--allow-skip KIND]...
// Exit code 0 when every case file ran and passed. A case kind without a C++ executor fails the
// run unless it is named with --allow-skip, in which case it is reported as SKIP.

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>

#include "cases.hpp"
#include "core/hash.hpp"

namespace fs = std::filesystem;
using namespace split::core;

namespace {

struct VectorResult {
    std::string file;
    std::size_t passed = 0;
    std::size_t failed = 0;
    std::string first_failure;
};

bool ReadFile(const fs::path& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    out = buf.str();
    return true;
}

template <typename T>
bool ParseNumber(const std::string& text, T& out) {
    if (text.empty()) {
        return false;
    }
    char* end = nullptr;
    errno = 0;
    if constexpr (std::is_signed_v<T>) {
        const long long v = std::strtoll(text.c_str(), &end, 10);
        out = static_cast<T>(v);
    } else {
        if (text[0] == '-') {
            return false;
        }
        const unsigned long long v = std::strtoull(text.c_str(), &end, 10);
        out = static_cast<T>(v);
    }
    return errno == 0 && end == text.c_str() + text.size();
}

VectorResult CheckLines(const fs::path& dir, const std::string& name,
                         const std::function<bool(const std::string&)>& check) {
    VectorResult r;
    r.file = name;
    std::string text;
    if (!ReadFile(dir / name, text)) {
        r.failed = 1;
        r.first_failure = "cannot read file";
        return r;
    }
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string::npos) {
            end = text.size();
        }
        const std::string line = text.substr(start, end - start);
        if (!line.empty()) {
            if (check(line)) {
                ++r.passed;
            } else {
                if (r.failed == 0) {
                    r.first_failure = line;
                }
                ++r.failed;
            }
        }
        start = end + 1;
    }
    return r;
}

// seed,key,hash,bucket. The key sits between the first comma and the last two.
bool Murmur32Line(const std::string& line) {
    const std::size_t a = line.find(',');
    const std::size_t c = line.rfind(',');
    if (a == std::string::npos || c == a) {
        return false;
    }
    const std::size_t b = line.rfind(',', c - 1);
    if (b == std::string::npos || b <= a) {
        return false;
    }
    std::int64_t seed = 0;
    std::uint32_t hashed = 0;
    std::uint32_t expected_bucket = 0;
    if (!ParseNumber(line.substr(0, a), seed) || !ParseNumber(line.substr(b + 1, c - b - 1), hashed) ||
        !ParseNumber(line.substr(c + 1), expected_bucket)) {
        return false;
    }
    const std::string key = line.substr(a + 1, b - a - 1);
    return Murmur332(key, seed) == hashed && Bucket(key, seed, HashAlgorithm::kMurmur) == expected_bucket;
}

// [seed,"key",hash,bucket]. The file has no escapes in keys; a backslash fails the line.
bool LegacyLine(const std::string& line) {
    if (line.size() < 2 || line.front() != '[' || line.back() != ']') {
        return false;
    }
    const std::size_t q1 = line.find('"');
    const std::size_t q2 = q1 == std::string::npos ? q1 : line.find('"', q1 + 1);
    if (q2 == std::string::npos || line.find('\\') != std::string::npos) {
        return false;
    }
    const std::string seed_text = line.substr(1, q1 - 1);
    if (seed_text.empty() || seed_text.back() != ',') {
        return false;
    }
    const std::string key = line.substr(q1 + 1, q2 - q1 - 1);
    const std::string rest = line.substr(q2 + 1, line.size() - q2 - 2);
    const std::size_t mid = rest.find(',', 1);
    if (rest.empty() || rest[0] != ',' || mid == std::string::npos) {
        return false;
    }
    std::int64_t seed = 0;
    std::int64_t hashed = 0;
    std::uint32_t expected_bucket = 0;
    if (!ParseNumber(seed_text.substr(0, seed_text.size() - 1), seed) ||
        !ParseNumber(rest.substr(1, mid - 1), hashed) || !ParseNumber(rest.substr(mid + 1), expected_bucket)) {
        return false;
    }
    return LegacyHash(key, seed) == hashed && Bucket(key, seed, HashAlgorithm::kLegacy) == expected_bucket;
}

// key,seed,hash.
bool Murmur128Line(const std::string& line) {
    const std::size_t b = line.rfind(',');
    const std::size_t a = b == std::string::npos || b == 0 ? std::string::npos : line.rfind(',', b - 1);
    if (a == std::string::npos) {
        return false;
    }
    std::uint32_t seed = 0;
    std::uint64_t hashed = 0;
    if (!ParseNumber(line.substr(a + 1, b - a - 1), seed) || !ParseNumber(line.substr(b + 1), hashed)) {
        return false;
    }
    return Murmur3128X64(line.substr(0, a), seed) == hashed;
}

// Two results agree when they are equal, or when both say the definitions could not be loaded: the message
// is each SDK's own wording.
bool SameOutcome(const Json& expected, const Json& actual) {
    if (actual == expected) return true;
    return expected.is_object() && actual.is_object() && expected.contains("exception") &&
           actual.contains("exception");
}

struct Failure {
    std::string where;
    Json expected;
    Json actual;
};

bool ReadJson(const fs::path& path, Json& out, std::string& error) {
    std::string text;
    if (!ReadFile(path, text)) {
        error = "cannot read file";
        return false;
    }
    try {
        out = Json::parse(text);
        return true;
    } catch (const Json::exception& e) {
        error = e.what();
        return false;
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr
            << "usage: split_conformance <conformance dir> [--verbose] [--only SUBSTRING] [--allow-skip KIND]...\n";
        return 2;
    }
    const fs::path root(argv[1]);
    bool verbose = false;
    std::string only;
    // A case file whose kind has no executor fails the run unless its kind is listed here.
    std::set<std::string> allow_skip;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--verbose")
            verbose = true;
        else if (arg == "--only" && i + 1 < argc)
            only = argv[++i];
        else if (arg == "--allow-skip" && i + 1 < argc)
            allow_skip.insert(argv[++i]);
        else {
            std::cerr << "unknown argument: " << arg << "\n";
            return 2;
        }
    }
    if (!fs::is_directory(root / "cases") || !fs::is_directory(root / "vectors")) {
        std::cerr << "not a conformance directory: " << root << "\n";
        return 2;
    }

    // Recorded differences for this SDK, under the "cpp" key of known-differences.json.
    std::map<std::string, Json> known;
    {
        Json doc;
        std::string error;
        if (ReadJson(root / "known-differences.json", doc, error) && doc.is_object()) {
            const auto it = doc.find("cpp");
            if (it != doc.end() && it->is_array()) {
                for (const auto& d : *it) {
                    if (d.is_object() && d.contains("case") && d["case"].is_string()) {
                        known[d["case"].get<std::string>()] = d.value("actual", Json());
                    }
                }
            }
        }
    }

    std::size_t passed = 0;
    std::size_t failed = 0;
    std::size_t skipped = 0;
    std::size_t differences = 0;
    std::vector<Failure> failures;

    std::vector<fs::path> files;
    for (const auto& entry : fs::recursive_directory_iterator(root / "cases")) {
        if (entry.is_regular_file() && entry.path().extension() == ".json") {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    for (const auto& path : files) {
        const std::string rel = fs::relative(path, root).generic_string();
        if (!only.empty() && rel.find(only) == std::string::npos) continue;
        Json doc;
        std::string error;
        if (!ReadJson(path, doc, error)) {
            ++failed;
            failures.push_back({rel + " :: load", Json(), Json(error)});
            continue;
        }
        const std::string kind = doc.value("kind", std::string("?"));
        std::vector<split_conformance::CaseResult> results;
        if (kind == "evaluation") {
            results = split_conformance::RunEvaluation(doc);
        } else if (kind == "validation") {
            results = split_conformance::RunValidation(doc);
        } else if (kind == "impressions") {
            results = split_conformance::RunImpressions(doc);
        } else if (kind == "localhost") {
            results = split_conformance::RunLocalhost(doc);
        } else if (kind == "sse") {
            results = split_conformance::RunSse(doc);
        } else if (allow_skip.count(kind) > 0) {
            std::cout << "SKIP " << rel << ": no C++ executor for kind " << kind << " yet (allowed)\n";
            ++skipped;
            continue;
        } else {
            ++failed;
            failures.push_back({rel + " :: no C++ executor for kind " + kind, Json(), Json()});
            continue;
        }
        for (auto& r : results) {
            const std::string reference = rel + "::" + r.id;
            const auto k = known.find(reference);
            if (k != known.end()) {
                if (r.actual == k->second && !SameOutcome(r.expected, r.actual)) {
                    ++differences;
                    if (verbose) std::cout << "DIFF " << reference << " (documented)\n";
                } else {
                    ++failed;
                    failures.push_back({reference + " [stale known difference]", k->second, r.actual});
                }
            } else if (SameOutcome(r.expected, r.actual)) {
                ++passed;
                if (verbose) std::cout << "PASS " << reference << "\n";
            } else {
                ++failed;
                failures.push_back({reference, r.expected, r.actual});
            }
        }
    }
    for (const auto& f : failures) {
        std::cout << "FAIL " << f.where << "\n  expected: " << f.expected.dump() << "\n  actual:   " << f.actual.dump()
                  << "\n";
    }
    if (!only.empty()) {
        std::cout << "cpp runner: " << passed << " passed, " << differences << " documented differences, " << failed
                  << " failed, " << skipped << " case files skipped\n";
        return failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    const fs::path vectors = root / "vectors";
    std::vector<VectorResult> results;
    for (const char* name :
         {"murmur3-sample-data-v2.csv", "murmur3-custom-uuids.csv", "murmur3-sample-data-non-alpha-numeric-v2.csv"}) {
        results.push_back(CheckLines(vectors, name, Murmur32Line));
    }
    results.push_back(CheckLines(vectors, "sample-data.jsonl", LegacyLine));
    results.push_back(CheckLines(vectors, "murmur128_test_suite.csv", Murmur128Line));
    for (const auto& r : results) {
        passed += r.passed;
        failed += r.failed + (r.passed == 0 ? 1 : 0);
        if (r.failed > 0 || r.passed == 0) {
            std::cout << "FAIL vectors/" << r.file << " :: " << r.failed << " mismatches\n";
            std::cout << "  first: " << r.first_failure << "\n";
        } else if (verbose) {
            std::cout << "PASS vectors/" << r.file << " (" << r.passed << " lines)\n";
        }
    }

    std::cout << "cpp runner: " << passed << " passed, " << differences << " documented differences, " << failed
              << " failed, " << skipped << " case files skipped\n";
    return failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
