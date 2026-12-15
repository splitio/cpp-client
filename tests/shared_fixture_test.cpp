// Runs the Dart SDK's shared evaluation fixtures (dart-client/packages/e2e/test/shared_data) against
// the C++ client-side SDK. The suites hold split definitions, segment members, and for each case a key,
// attributes, the treatment and config it must produce and the impression it must record.
//
// This mirrors dart-client/packages/e2e/test/shared_evaluation_test.dart and its MockBackend:
//   - one factory per suite, created for the key `user_c` on a loopback server that serves
//     /splitChanges from split_changes.json, /memberships/<key> from segments/*.json ("added") and
//     accepts impressions;
//   - every case runs on a client for its own (matching key, bucketing key), waited until ready;
//   - the factory is destroyed at the end, which flushes the impressions, and each case is looked up
//     in what was posted to /testImpressions/bulk (feature, key, treatment, change number, label and
//     bucketing key must agree, the timestamp must be a positive integer). A case with no expected
//     impression must not have recorded one for its flag and key.
//
// Set SPLIT_DART_FIXTURES_DIR to the shared_data directory; without it the cases skip themselves. With
// SPLIT_DART_FIXTURES_NORMALIZE=1 the shapes only the Dart parser accepts are first rewritten into the wire
// format (ToWireFormat), which shows what is left once the parsing differences are out of the way.
// Every disagreement is reported with the suite, the case number and the case name. The ones that are
// understood are listed in kKnown below and do not fail the run; anything else does.

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "check.hpp"
#include "core/json.hpp"
#include "mock_server.hpp"
#include "split/client_side.hpp"

using namespace std::chrono_literals;
using split::core::Json;

namespace {

constexpr const char* kEnv = "SPLIT_DART_FIXTURES_DIR";

namespace fs = std::filesystem;

std::string ReadFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

bool EndsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string PercentDecode(const std::string& in) {
    std::string out;
    for (std::size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size() + 0 && std::isxdigit(static_cast<unsigned char>(in[i + 1])) != 0 &&
            std::isxdigit(static_cast<unsigned char>(in[i + 2])) != 0) {
            out.push_back(static_cast<char>(std::stoi(in.substr(i + 1, 2), nullptr, 16)));
            i += 2;
        } else {
            out.push_back(in[i]);
        }
    }
    return out;
}

// Rewrites the shapes only the Dart parser accepts into the wire format, so that a run can get past them to the
// behaviour behind: stringMatcherData {"value": v} to v, prerequisites {featureFlagName, treatments} to {n, ts},
// and a rule-based segment without trafficTypeName gets "user".
void ToWireFormat(Json& node) {
    if (node.is_array()) {
        for (auto& item : node) ToWireFormat(item);
        return;
    }
    if (!node.is_object()) return;
    const auto data = node.find("stringMatcherData");
    if (data != node.end() && data->is_object() && data->contains("value")) *data = (*data)["value"];
    const auto prerequisites = node.find("prerequisites");
    if (prerequisites != node.end() && prerequisites->is_array()) {
        for (auto& p : *prerequisites) {
            if (p.contains("featureFlagName")) p["n"] = p["featureFlagName"], p.erase("featureFlagName");
            if (p.contains("treatments")) p["ts"] = p["treatments"], p.erase("treatments");
        }
    }
    for (auto& [name, child] : node.items()) ToWireFormat(child);
}

bool NormalizeToWireFormat() { return std::getenv("SPLIT_DART_FIXTURES_NORMALIZE") != nullptr; }

// The backend of one suite, like Dart's MockBackend.stubFromFixtures.
class FixtureBackend {
public:
    explicit FixtureBackend(const fs::path& suite_dir)
        : split_changes_(Json::parse(ReadFile(suite_dir / "split_changes.json"))),
          server_([this](const split_test::Request& r) { return Serve(r); }) {
        if (NormalizeToWireFormat()) {
            ToWireFormat(split_changes_);
            for (auto& segment : split_changes_["rbs"]["d"]) {
                if (!segment.contains("trafficTypeName")) segment["trafficTypeName"] = "user";
            }
        }
        const fs::path segments = suite_dir / "segments";
        if (fs::is_directory(segments)) {
            for (const auto& entry : fs::directory_iterator(segments)) {
                if (entry.path().extension() != ".json") continue;
                const Json data = Json::parse(ReadFile(entry.path()));
                std::set<std::string>& members = segments_[entry.path().stem().string()];
                for (const auto& key : data.value("added", Json::array())) members.insert(key.get<std::string>());
            }
        }
    }

    const std::string& Url() const {
        return server_url_cache_.empty() ? (server_url_cache_ = server_.Url()) : server_url_cache_;
    }

    // Every {"f":feature, "k":..., ...} impression posted so far, flattened as Dart's postedImpressionsFlat.
    std::vector<Json> PostedImpressions() const {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<Json> flat;
        for (const auto& body : impression_bodies_) {
            const Json groups = Json::parse(body, nullptr, false);
            if (!groups.is_array()) continue;
            for (const auto& group : groups) {
                for (const auto& imp : group.value("i", Json::array())) {
                    Json copy = imp;
                    copy["f"] = group.value("f", "");
                    flat.push_back(std::move(copy));
                }
            }
        }
        return flat;
    }

    std::size_t MembershipRequests() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return membership_requests_;
    }

private:
    split_test::Response Serve(const split_test::Request& r) {
        if (EndsWith(r.path, "/splitChanges")) {
            // The fixture is the first page; every later request is "nothing new" at the same change numbers.
            if (r.Param("since") == "-1") return {200, split_changes_.dump()};
            const auto cn = [&](const char* section) {
                return split_changes_.value(section, Json::object()).value("t", -1);
            };
            return {200, Json{{"ff", {{"d", Json::array()}, {"s", cn("ff")}, {"t", cn("ff")}}},
                              {"rbs", {{"d", Json::array()}, {"s", cn("rbs")}, {"t", cn("rbs")}}}}
                             .dump()};
        }
        const std::string memberships = "/api/memberships/";
        if (r.raw_path.rfind(memberships, 0) == 0) {
            const std::string key = PercentDecode(r.raw_path.substr(memberships.size()));
            Json names = Json::array();
            for (const auto& [name, members] : segments_) {
                if (members.count(key) > 0) names.push_back(Json{{"n", name}});
            }
            std::lock_guard<std::mutex> lock(mutex_);
            ++membership_requests_;
            return {200, Json{{"ms", {{"k", names}, {"cn", 1000}}}, {"ls", {{"k", Json::array()}, {"cn", -1}}}}.dump()};
        }
        if (r.method == "POST" && EndsWith(r.path, "/testImpressions/bulk")) {
            std::lock_guard<std::mutex> lock(mutex_);
            impression_bodies_.push_back(r.body);
        }
        return {200, ""};
    }

    Json split_changes_;
    std::map<std::string, std::set<std::string>> segments_;
    mutable std::mutex mutex_;
    std::vector<std::string> impression_bodies_;
    std::size_t membership_requests_ = 0;
    mutable std::string server_url_cache_;
    split_test::MockServer server_;
};

split::Value ToValue(const Json& v) {
    if (v.is_null()) return nullptr;
    if (v.is_boolean()) return v.get<bool>();
    if (v.is_number_integer()) return v.get<std::int64_t>();
    if (v.is_number()) return v.get<double>();
    if (v.is_array()) {
        std::vector<std::string> items;
        for (const auto& item : v) items.push_back(item.is_string() ? item.get<std::string>() : item.dump());
        return items;
    }
    return v.is_string() ? v.get<std::string>() : v.dump();
}

std::string Describe(const Json& v) { return v.is_null() ? "null" : v.dump(); }

struct Tally {
    int cases = 0;
    int treatments_ok = 0;
    int configs_checked = 0;
    int configs_ok = 0;
    int impressions_expected = 0;
    int impressions_ok = 0;
    int absent_expected = 0;
    int absent_ok = 0;
    int known = 0;
};

struct Diff {
    std::size_t index;
    std::string name;
    std::string what;
};
std::vector<Diff> diffs;  // of the suite being run

void Differ(const std::string&, std::size_t index, const std::string& name, const std::string& what) {
    diffs.push_back({index, name, what});
}

// Differences that are understood and not (yet) fixed, keyed by the suite and the flag a case evaluates.
// A listed flag that stops differing fails the test, so the list cannot go stale. Set
// SPLIT_DART_FIXTURES_STRICT=1 to count them as failures.
struct KnownDifference {
    const char* suite;
    const char* flag;
    const char* reason;
    // True when the difference comes from the shape of the fixture, which a normalized run removes.
    bool shape;
};

// The Dart parser accepts shapes the Split wire format does not use; the C++ parser, like the other
// SDKs' (Python, Rust, JavaScript), follows the wire format and drops what it cannot read.
constexpr const char* kStringMatcherObject =
    "fixture writes stringMatcherData as {\"value\": ...}; the wire format is a plain string, so C++ drops the flag";
constexpr const char* kNegateMissingAttribute =
    "negated matcher on a missing attribute: Dart returns false (spec 5.4), C++ negates the miss like Python/Rust";
constexpr const char* kRbsWithoutTrafficType =
    "fixture's rule-based segment has no trafficTypeName; C++ rejects the segment, so the flag errors to control";
constexpr const char* kPrerequisiteShape =
    "fixture writes prerequisites as {featureFlagName, treatments}; the wire format is {n, ts}, so C++ drops the flag";

const KnownDifference kKnown[] = {
    {"matchers_suite", "flag_matches_string", kStringMatcherObject, true},
    {"matchers_suite", "flag_equal_to_semver", kStringMatcherObject, true},
    {"matchers_suite", "flag_greater_than_or_equal_to_semver", kStringMatcherObject, true},
    {"matchers_suite", "flag_less_than_or_equal_to_semver", kStringMatcherObject, true},
    {"matchers_suite", "flag_negate_matches_string", kStringMatcherObject, true},
    {"matchers_suite", "flag_negate_matches_string", kNegateMissingAttribute, false},
    {"matchers_suite", "flag_in_rule_based_segment", kRbsWithoutTrafficType, true},
    {"engine_features_suite", "flag_with_prerequisite", kPrerequisiteShape, true},
};

// Reports each difference, as a failure unless it is a known one, and each known entry that no longer differs.
void ReportDiffs(const std::string& suite, const Json& cases, Tally& tally) {
    const bool strict = std::getenv("SPLIT_DART_FIXTURES_STRICT") != nullptr;
    std::set<const KnownDifference*> still_differ;
    for (const auto& d : diffs) {
        const std::string flag = cases[d.index].at("flagName");
        std::string reasons;
        for (const auto& k : kKnown) {
            if (suite != k.suite || flag != k.flag || (k.shape && NormalizeToWireFormat())) continue;
            still_differ.insert(&k);
            reasons += std::string(reasons.empty() ? "" : "; ") + k.reason;
        }
        const std::string line =
            "DIFF " + suite + " case " + std::to_string(d.index + 1) + " \"" + d.name + "\": " + d.what;
        if (!reasons.empty() && !strict) {
            std::cout << "  known " << line.substr(0, 150) << "\n";
            ++tally.known;
        } else {
            split_test::RecordFailure(__FILE__, __LINE__, line);
        }
    }
    for (const auto& k : kKnown) {
        if (suite != k.suite || (k.shape && NormalizeToWireFormat())) continue;
        if (still_differ.count(&k) > 0) {
            std::cout << "  known cause (" << k.flag << "): " << k.reason << "\n";
        } else {
            split_test::RecordFailure(__FILE__, __LINE__,
                                      std::string("known difference no longer occurs, remove it: ") + k.suite + " " +
                                          k.flag + " (" + k.reason + ")");
        }
    }
}

void RunSuite(const std::string& suite) {
    const char* root = split_test::Fixture(kEnv);
    if (root == nullptr) SKIP_FIXTURE(kEnv);
    const fs::path dir = fs::path(root) / suite;
    if (!fs::is_regular_file(dir / "test_cases.json")) {
        split_test::RecordFailure(__FILE__, __LINE__, "suite " + suite + " is not in " + root);
        return;
    }
    const Json cases = Json::parse(ReadFile(dir / "test_cases.json"));

    FixtureBackend backend(dir);
    std::mutex log_mutex;
    std::vector<std::string> logs;
    split::Config config;
    config.urls = split::ServiceUrls::FromSplitProxy(backend.Url());
    config.streaming_enabled = false;
    config.features_refresh_rate = std::chrono::seconds(9999);
    config.segments_refresh_rate = std::chrono::seconds(9999);
    config.impressions_mode = split::ImpressionsMode::kDebug;
    config.logger = [&](split::LogLevel level, const std::string& message) {
        if (level == split::LogLevel::kDebug || level == split::LogLevel::kInfo) return;
        std::lock_guard<std::mutex> lock(log_mutex);
        logs.push_back(message);
    };

    // Dart creates the factory for user_c, whose memberships carry the segment cases.
    auto factory = split::client_side::SplitFactory::Create("fake-api-key", "user_c", config);
    if (!factory.WaitUntilReady(10s)) {
        split_test::RecordFailure(__FILE__, __LINE__, suite + ": the factory did not become ready");
        factory.Destroy();
        return;
    }

    Tally tally;
    diffs.clear();
    for (std::size_t i = 0; i < cases.size(); ++i) {
        const Json& tc = cases[i];
        const std::string name = tc.at("test");
        const std::string method = tc.at("method");
        const std::string flag = tc.at("flagName");
        const split::Key key = tc.at("bucketingKey").is_null() ? split::Key(tc.at("key").get<std::string>())
                                                               : split::Key(tc.at("key").get<std::string>(),
                                                                            tc.at("bucketingKey").get<std::string>());
        split::Attributes attributes;
        for (const auto& [attr, value] : tc.at("attributes").items()) attributes.emplace(attr, ToValue(value));
        ++tally.cases;

        auto client = factory.client(key);
        if (!client.WaitUntilReady(5s)) {
            Differ(suite, i, name, "client for key " + key.matching_key + " did not become ready");
            continue;
        }
        const split::Attributes* attrs = attributes.empty() ? nullptr : &attributes;
        const std::string want = tc.at("expectedTreatment");
        std::string got;
        if (method == "getTreatment") {
            got = client.GetTreatment(flag, attrs);
        } else if (method == "getTreatmentWithConfig") {
            const auto result = client.GetTreatmentWithConfig(flag, attrs);
            got = result.treatment;
            const Json want_config = tc.at("expectedConfig");
            const Json got_config = result.config ? Json(*result.config) : Json(nullptr);
            ++tally.configs_checked;
            if (want_config == got_config) {
                ++tally.configs_ok;
            } else {
                Differ(suite, i, name, "config: got " + Describe(got_config) + ", want " + Describe(want_config));
            }
        } else {
            Differ(suite, i, name, "unknown method " + method);
            continue;
        }
        if (got == want) {
            ++tally.treatments_ok;
        } else {
            Differ(suite, i, name,
                   "treatment: got \"" + got + "\", want \"" + want + "\" (flag " + flag + ", key " + key.matching_key +
                       ")");
        }
    }

    factory.client().Flush(10s);
    factory.Destroy();  // flushes what is left

    const std::vector<Json> posted = backend.PostedImpressions();
    for (std::size_t i = 0; i < cases.size(); ++i) {
        const Json& tc = cases[i];
        const std::string name = tc.at("test");
        const std::string flag = tc.at("flagName");
        const Json& expected = tc.at("expectedImpression");
        if (expected.is_null()) {
            ++tally.absent_expected;
            const auto stray = std::count_if(posted.begin(), posted.end(), [&](const Json& imp) {
                return imp.value("f", "") == flag && imp.value("k", "") == tc.at("key").get<std::string>();
            });
            if (stray == 0) {
                ++tally.absent_ok;
            } else {
                Differ(suite, i, name,
                       "no impression was expected, but " + std::to_string(stray) + " was recorded for " + flag);
            }
            continue;
        }
        ++tally.impressions_expected;
        const auto field = [](const Json& obj, const char* f) { return obj.contains(f) ? obj.at(f) : Json(nullptr); };
        const Json* match = nullptr;
        for (const auto& imp : posted) {
            if (imp.value("f", "") != flag) continue;
            bool same = true;
            for (const char* f : {"k", "t", "c", "r", "b"}) same = same && field(imp, f) == field(expected, f);
            if (same) {
                match = &imp;
                break;
            }
        }
        if (match == nullptr) {
            std::string recorded;
            for (const auto& imp : posted) {
                if (imp.value("f", "") == flag && field(imp, "k") == field(expected, "k")) recorded += " " + imp.dump();
            }
            Differ(suite, i, name,
                   "impression missing: want " + expected.dump() +
                       (recorded.empty() ? ", none recorded for the flag and key" : ", recorded:" + recorded));
        } else if (!match->contains("m") || !(*match)["m"].is_number_integer() ||
                   (*match)["m"].get<std::int64_t>() <= 0) {
            Differ(suite, i, name, "impression timestamp is not a positive integer: " + match->dump());
        } else {
            ++tally.impressions_ok;
        }
    }

    ReportDiffs(suite, cases, tally);
    {
        std::lock_guard<std::mutex> lock(log_mutex);
        for (const auto& line : logs) {
            if (line.find("does not exist in this environment") != std::string::npos) continue;  // the dropped flags
            std::cout << "  [" << suite << "] sdk log: " << line << "\n";
        }
    }
    std::cout << "shared_fixture " << suite << ": " << tally.cases << " cases, treatments " << tally.treatments_ok
              << "/" << tally.cases << ", configs " << tally.configs_ok << "/" << tally.configs_checked
              << ", impressions " << tally.impressions_ok << "/" << tally.impressions_expected << ", no-impression "
              << tally.absent_ok << "/" << tally.absent_expected << ", known differences " << tally.known << "\n";
}

}  // namespace

SPLIT_TEST(shared_fixture_basic_evaluation_suite) { RunSuite("basic_evaluation_suite"); }
SPLIT_TEST(shared_fixture_matchers_suite) { RunSuite("matchers_suite"); }
SPLIT_TEST(shared_fixture_engine_features_suite) { RunSuite("engine_features_suite"); }
