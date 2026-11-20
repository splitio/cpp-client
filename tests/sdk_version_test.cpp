// What each flavor sends as its SDK version: the `SplitSDKVersion` header on every request, the
// streaming auth query, and the impression listener's `sdk_language_version`.

#include <chrono>
#include <iostream>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "check.hpp"
#include "core/json.hpp"
#include "mock_server.hpp"
#include "split/client_side.hpp"
#include "split/server_side.hpp"
#include "split/version.hpp"

using namespace std::chrono_literals;
using split::core::Json;

namespace {

bool EndsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

// One flag that is on for every key.
Json AlwaysOn() {
    const Json matcher{{"keySelector", {{"trafficType", "user"}}}, {"matcherType", "ALL_KEYS"}, {"negate", false}};
    return Json{
        {"trafficTypeName", "user"},
        {"name", "always_on"},
        {"trafficAllocation", 100},
        {"trafficAllocationSeed", 1},
        {"seed", 1},
        {"status", "ACTIVE"},
        {"killed", false},
        {"defaultTreatment", "off"},
        {"changeNumber", 10},
        {"algo", 2},
        {"conditions", Json::array({Json{{"conditionType", "ROLLOUT"},
                                         {"matcherGroup", {{"combiner", "AND"}, {"matchers", Json::array({matcher})}}},
                                         {"partitions", Json::array({Json{{"treatment", "on"}, {"size", 100}}})},
                                         {"label", "default rule"}}})}};
}

// True once the server has seen a request whose path contains `part`.
bool WaitForRequest(const split_test::MockServer& server, const std::string& part) {
    const auto give_up = std::chrono::steady_clock::now() + 10s;
    while (std::chrono::steady_clock::now() < give_up) {
        for (const auto& r : server.requests()) {
            if (r.path.find(part) != std::string::npos) return true;
        }
        std::this_thread::sleep_for(5ms);
    }
    return false;
}

split_test::Response Serve(const split_test::Request& r) {
    if (EndsWith(r.path, "/splitChanges")) {
        const bool first = r.Param("since") == "-1";
        return {
            200,
            Json{{"ff", {{"d", first ? Json::array({AlwaysOn()}) : Json::array()}, {"s", first ? -1 : 10}, {"t", 10}}},
                 {"rbs", {{"d", Json::array()}, {"s", -1}, {"t", -1}}}}
                .dump()};
    }
    if (r.path.find("/memberships/") != std::string::npos) return {200, R"({"ms":{"k":[]},"ls":{"k":[]}})"};
    if (EndsWith(r.path, "/v2/auth")) return {200, R"({"pushEnabled":false})"};
    return {200, ""};
}

// The configuration of either product: `Config` is split::client_side::Config or split::server_side::Config.
template <typename Config>
Config ConfigFor(const split_test::MockServer& server, std::vector<split::ImpressionData>* seen, std::mutex* mutex) {
    Config config;
    config.urls = split::ServiceUrls::FromSplitProxy(server.Url());
    config.streaming_enabled = true;  // so that the auth request is made too
    config.features_refresh_rate = 50ms;
    config.segments_refresh_rate = 50ms;
    config.impressions_mode = split::ImpressionsMode::kDebug;
    config.logger = [](split::LogLevel, const std::string&) {};
    config.impression_listener = [seen, mutex](const split::ImpressionData& data) {
        std::lock_guard<std::mutex> lock(*mutex);
        seen->push_back(data);
    };
    return config;
}

// Every request the SDK made carried `expected`, and the kinds of request that matter were made.
void CheckHeaders(const split_test::MockServer& server, const std::string& expected,
                  const std::vector<std::string>& required_paths) {
    const auto requests = server.requests();
    CHECK(!requests.empty());
    for (const auto& r : requests) {
        CHECK_EQ(r.header("splitsdkversion"), expected);
        if (r.header("splitsdkversion") != expected) std::cerr << "    on " << r.method << " " << r.path << "\n";
    }
    for (const auto& path : required_paths) {
        bool made = false;
        for (const auto& r : requests) made = made || r.path.find(path) != std::string::npos;
        CHECK(made);
        if (!made) std::cerr << "    no request to " << path << "\n";
    }
}

}  // namespace

SPLIT_TEST(client_side_flavor_sends_cpp_st_version) {
    split_test::MockServer server(Serve);
    std::vector<split::ImpressionData> seen;
    std::mutex mutex;
    auto factory = split::client_side::SplitFactory::Create(
        "client-sdk-key", "alice", ConfigFor<split::client_side::Config>(server, &seen, &mutex));
    CHECK(split_test::Ready(factory, 10s));
    CHECK_EQ(factory.client().GetTreatment("always_on"), "on");
    CHECK(WaitForRequest(server, "/v2/auth"));
    factory.Destroy();  // flushes the impressions and the telemetry

    CheckHeaders(server, split::ClientSideSdkVersion(),
                 {"/splitChanges", "/memberships/alice", "/testImpressions/bulk", "/v2/auth"});
    std::lock_guard<std::mutex> lock(mutex);
    CHECK_EQ(seen.size(), 1u);
    if (!seen.empty()) CHECK_EQ(seen[0].sdk_language_version, std::string(split::ClientSideSdkVersion()));
}

SPLIT_TEST(server_side_flavor_sends_cpp_mt_version) {
    split_test::MockServer server(Serve);
    std::vector<split::ImpressionData> seen;
    std::mutex mutex;
    auto factory = split::server_side::SplitFactory::Create(
        "server-sdk-key", ConfigFor<split::server_side::Config>(server, &seen, &mutex));
    CHECK(split_test::Ready(factory, 10s));
    CHECK_EQ(factory.client().GetTreatment("alice", "always_on"), "on");
    CHECK(WaitForRequest(server, "/v2/auth"));
    factory.Destroy();

    CheckHeaders(server, split::ServerSideSdkVersion(), {"/splitChanges", "/testImpressions/bulk", "/v2/auth"});
    std::lock_guard<std::mutex> lock(mutex);
    CHECK_EQ(seen.size(), 1u);
    if (!seen.empty()) CHECK_EQ(seen[0].sdk_language_version, std::string(split::ServerSideSdkVersion()));
}

SPLIT_TEST(the_two_flavors_report_different_versions_on_the_wire) {
    split_test::MockServer client_server(Serve);
    split_test::MockServer server_server(Serve);
    std::vector<split::ImpressionData> seen;
    std::mutex mutex;
    auto client = split::client_side::SplitFactory::Create(
        "client-sdk-key", "alice", ConfigFor<split::client_side::Config>(client_server, &seen, &mutex));
    auto server = split::server_side::SplitFactory::Create(
        "server-sdk-key", ConfigFor<split::server_side::Config>(server_server, &seen, &mutex));
    CHECK(split_test::Ready(client, 10s));
    CHECK(split_test::Ready(server, 10s));
    CHECK(WaitForRequest(client_server, "/v2/auth"));
    CHECK(WaitForRequest(server_server, "/v2/auth"));
    client.Destroy();
    server.Destroy();
    std::set<std::string> client_versions;
    std::set<std::string> server_versions;
    for (const auto& r : client_server.requests()) client_versions.insert(r.header("splitsdkversion"));
    for (const auto& r : server_server.requests()) server_versions.insert(r.header("splitsdkversion"));
    CHECK((client_versions == std::set<std::string>{split::ClientSideSdkVersion()}));
    CHECK((server_versions == std::set<std::string>{split::ServerSideSdkVersion()}));
}
