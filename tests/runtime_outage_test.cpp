// Outage tests: what a client-side device sees when the service fails after it was healthy, never
// answers, or sends data that is not what it promised. The application must never hang, throw or
// lose the flags it already has, and the SDK must pick the service up again when it recovers.
#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>

#include "check.hpp"
#include "core/json.hpp"
#include "legacy_client.hpp"
#include "mock_server.hpp"
#include "split/client_side.hpp"
#include "split/split.hpp"

using namespace std::chrono_literals;
using split::core::Json;

namespace {

// What the fake service does with the next requests for flags and memberships.
enum class Behaviour {
    kHealthy,
    kServerError,    // HTTP 500
    kHang,           // answers only after `hang_ms`, long after the SDK's read timeout
    kTruncatedBody,  // HTTP 200 and half of a valid JSON body, then the connection closes
    kNotJson,        // HTTP 200 and text that is not JSON
    kEmptyBody,      // HTTP 200 and nothing
    kWrongShape,     // HTTP 200 and valid JSON of the wrong kind
    kRedirectLoop,   // HTTP 302 to the same address, forever
    kBadGzip,        // HTTP 200 announced as gzip, with bytes that are not gzip
    kHugeHeader,     // HTTP 200 with a 1 MB header value
    kOversizedBody,  // HTTP 200 and ten times the response size limit, streamed
    kSlowDrip,       // HTTP 200 and a body that arrives one byte every 20 ms, for as long as the client listens
};

Json MakeFlag(const std::string& treatment, std::int64_t change_number) {
    return Json{
        {"trafficTypeName", "user"},
        {"name", "f"},
        {"trafficAllocation", 100},
        {"trafficAllocationSeed", 1},
        {"seed", 1},
        {"status", "ACTIVE"},
        {"killed", false},
        {"defaultTreatment", "off"},
        {"changeNumber", change_number},
        {"algo", 2},
        {"configurations", Json::object()},
        {"sets", Json::array()},
        {"conditions", Json::array({Json{{"conditionType", "ROLLOUT"},
                                         {"matcherGroup",
                                          {{"combiner", "AND"},
                                           {"matchers", Json::array({Json{{"keySelector", {{"trafficType", "user"}}},
                                                                          {"matcherType", "ALL_KEYS"},
                                                                          {"negate", false}}})}}},
                                         {"partitions", Json::array({Json{{"treatment", treatment}, {"size", 100}}})},
                                         {"label", "default rule"}}})}};
}

bool EndsWith(const std::string& text, const std::string& suffix) {
    return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

template <typename F>
bool WaitUntil(F ready, int tries = 600) {
    for (int i = 0; i < tries; ++i) {
        if (ready()) return true;
        std::this_thread::sleep_for(10ms);
    }
    return ready();
}

// A service whose flag "f" evaluates to "v<version>" and whose behaviour a test can change at any time.
struct Service {
    std::atomic<Behaviour> behaviour{Behaviour::kHealthy};
    std::atomic<int> version{1};
    int hang_ms = 1500;
    std::unique_ptr<split_test::MockServer> server;

    Service() {
        server = std::make_unique<split_test::MockServer>([this](const split_test::Request& r) { return Answer(r); });
    }

    split_test::Response Answer(const split_test::Request& r) {
        const bool data = EndsWith(r.path, "/splitChanges") || r.raw_path.rfind("/api/memberships/", 0) == 0;
        if (!data) return {200, ""};
        const Json good = Good(r);
        switch (behaviour.load()) {
            case Behaviour::kHealthy: return {200, good.dump()};
            case Behaviour::kServerError: return {500, "{}"};
            case Behaviour::kHang: return {200, good.dump(), hang_ms};
            case Behaviour::kNotJson: return {200, "<html>captive portal</html>"};
            case Behaviour::kEmptyBody: return {200, ""};
            case Behaviour::kWrongShape: return {200, "[1,2,3]"};
            case Behaviour::kRedirectLoop: {
                split_test::Response res{302};
                res.headers["Location"] = r.raw_path + "?" + r.raw_query;
                return res;
            }
            case Behaviour::kBadGzip: {
                split_test::Response res{200, "this is not gzip data"};
                res.headers["Content-Encoding"] = "gzip";
                return res;
            }
            case Behaviour::kHugeHeader: {
                split_test::Response res{200, good.dump()};
                res.headers["X-Padding"] = std::string(1024 * 1024, 'a');
                return res;
            }
            case Behaviour::kSlowDrip: {
                split_test::Response res{200};
                res.stream = [](const split_test::Writer& write) {
                    for (int i = 0; i < 100000; ++i) {
                        if (!write(" ")) return;
                        std::this_thread::sleep_for(20ms);
                    }
                };
                return res;
            }
            case Behaviour::kOversizedBody: {
                split_test::Response res{200};
                res.stream = [](const split_test::Writer& write) {
                    const std::string chunk(1024 * 1024, ' ');
                    for (int i = 0; i < 80; ++i) {
                        if (!write(chunk)) return;
                    }
                };
                return res;
            }
            case Behaviour::kTruncatedBody: {
                const std::string body = good.dump();
                split_test::Response res{200};
                res.stream = [body](const split_test::Writer& write) { write(body.substr(0, body.size() / 2)); };
                return res;
            }
        }
        return {500, "{}"};
    }

    Json Good(const split_test::Request& r) const {
        if (!EndsWith(r.path, "/splitChanges")) {
            return Json{{"ms", {{"k", Json::array()}}}, {"ls", {{"k", Json::array()}, {"cn", 1}}}};
        }
        const std::int64_t since = std::stoll(r.Param("since").empty() ? "-1" : r.Param("since"));
        const std::int64_t current = version.load();
        const Json flags =
            since < current ? Json::array({MakeFlag("v" + std::to_string(current), current)}) : Json::array();
        return Json{{"ff", {{"d", flags}, {"s", since}, {"t", current}}},
                    {"rbs", {{"d", Json::array()}, {"s", -1}, {"t", -1}}}};
    }

    std::size_t FlagRequests() const { return server->Requests("/splitChanges").size(); }
};

split::client_side::Config DeviceConfig(const Service& service) {
    split::client_side::Config config;
    config.urls = split::ServiceUrls::FromSplitProxy(service.server->Url());
    config.streaming_enabled = false;
    config.features_refresh_rate = 50ms;
    config.segments_refresh_rate = 50ms;
    config.connection_timeout = 300ms;
    config.flush_timeout = 1s;
    config.logger = [](split::LogLevel, const std::string&) {};
    return config;
}

split::client_side::SplitFactory MakeFactory(const Service& service) {
    return split::client_side::SplitFactory("outage-test-sdk-key", "device", DeviceConfig(service));
}

}  // namespace

SPLIT_TEST(outage_after_ready_keeps_serving_the_flags_it_has_and_recovers) {
    Service service;
    auto factory = MakeFactory(service);
    factory.BlockUntilReady(10s);
    auto client = LegacyClient(factory);
    CHECK_EQ(client.GetTreatment("device", "f"), "v1");

    service.behaviour = Behaviour::kServerError;
    const std::size_t before = service.FlagRequests();
    CHECK(WaitUntil([&] { return service.FlagRequests() >= before + 4; }));  // it keeps trying
    CHECK(factory.IsReady());
    CHECK_EQ(client.GetTreatment("device", "f"), "v1");  // nothing is lost to the outage

    service.version = 2;
    service.behaviour = Behaviour::kHealthy;
    CHECK(WaitUntil([&] { return client.GetTreatment("device", "f") == "v2"; }));
    factory.Destroy();
}

// Each byte arrives before any "no data" timeout, so only the SDK's own bounds protect the application.
SPLIT_TEST(a_service_that_drips_its_answer_does_not_block_evaluation_or_destroy) {
    Service service;
    service.behaviour = Behaviour::kSlowDrip;
    auto factory = MakeFactory(service);
    auto client = LegacyClient(factory);
    CHECK(WaitUntil([&] { return service.FlagRequests() >= 1; }));
    std::this_thread::sleep_for(500ms);

    const auto evaluating = std::chrono::steady_clock::now();
    CHECK_EQ(client.GetTreatment("device", "f"), "control");
    CHECK(std::chrono::steady_clock::now() - evaluating < 200ms);
    CHECK(!factory.IsReady());

    const auto destroying = std::chrono::steady_clock::now();
    factory.Destroy();
    CHECK(std::chrono::steady_clock::now() - destroying < 4s);
}

SPLIT_TEST(a_service_that_never_answers_does_not_block_evaluation_or_destroy) {
    Service service;
    service.behaviour = Behaviour::kHang;
    service.hang_ms = 2000;
    auto factory = MakeFactory(service);

    bool timed_out = false;
    const auto waited = std::chrono::steady_clock::now();
    try {
        factory.BlockUntilReady(600ms);
    } catch (const split::SdkError& e) {
        timed_out = e.kind() == split::SdkError::Kind::kTimeout;
    }
    CHECK(timed_out);
    CHECK(std::chrono::steady_clock::now() - waited < 3s);

    auto client = LegacyClient(factory);
    const auto asked = std::chrono::steady_clock::now();
    CHECK_EQ(client.GetTreatment("device", "f"), "control");
    CHECK(std::chrono::steady_clock::now() - asked < 200ms);  // evaluation never waits for the network
    CHECK(!factory.IsReady());

    const auto destroying = std::chrono::steady_clock::now();
    factory.Destroy();
    CHECK(std::chrono::steady_clock::now() - destroying < 4s);
}

// The first synchronization retries with a growing wait (2 s, 4 s, 8 s ... up to 10 minutes), so each bad
// answer gets its own factory and the test looks at the first attempt and the one after it. See the
// "initial synchronization backoff" entry in docs/open-questions.md.
SPLIT_TEST(bad_responses_never_make_the_sdk_ready_or_crash_it_and_it_recovers) {
    for (const Behaviour bad : {Behaviour::kNotJson, Behaviour::kTruncatedBody, Behaviour::kEmptyBody,
                                Behaviour::kWrongShape, Behaviour::kServerError, Behaviour::kRedirectLoop,
                                Behaviour::kBadGzip, Behaviour::kHugeHeader, Behaviour::kOversizedBody}) {
        Service service;
        service.behaviour = bad;
        auto factory = MakeFactory(service);
        auto client = LegacyClient(factory);
        CHECK(WaitUntil([&] { return service.FlagRequests() >= 1; }));
        CHECK(!factory.IsReady());
        CHECK_EQ(client.GetTreatment("device", "f"), "control");

        // The service is healthy again; the next scheduled attempt (2 s after the first) succeeds.
        service.behaviour = Behaviour::kHealthy;
        CHECK(WaitUntil([&] { return factory.IsReady(); }, 800));
        CHECK_EQ(client.GetTreatment("device", "f"), "v1");
        factory.Destroy();
    }
}

SPLIT_TEST(bad_responses_after_ready_do_not_corrupt_the_flags_it_has) {
    Service service;
    auto factory = MakeFactory(service);
    factory.BlockUntilReady(10s);
    auto client = LegacyClient(factory);
    CHECK_EQ(client.GetTreatment("device", "f"), "v1");

    service.version = 2;  // a newer version exists, but every answer is damaged
    for (const Behaviour bad :
         {Behaviour::kNotJson, Behaviour::kTruncatedBody, Behaviour::kEmptyBody, Behaviour::kWrongShape,
          Behaviour::kRedirectLoop, Behaviour::kBadGzip, Behaviour::kHugeHeader, Behaviour::kOversizedBody}) {
        service.behaviour = bad;
        const std::size_t before = service.FlagRequests();
        CHECK(WaitUntil([&] { return service.FlagRequests() >= before + 3; }));
        CHECK(factory.IsReady());
        CHECK_EQ(client.GetTreatment("device", "f"), "v1");
    }

    service.behaviour = Behaviour::kHealthy;
    CHECK(WaitUntil([&] { return client.GetTreatment("device", "f") == "v2"; }));
    factory.Destroy();
}

SPLIT_TEST(a_flapping_service_converges_on_the_latest_version) {
    Service service;
    auto factory = MakeFactory(service);
    factory.BlockUntilReady(10s);
    auto client = LegacyClient(factory);

    for (int round = 2; round <= 8; ++round) {
        service.version = round;
        service.behaviour = round % 2 == 0 ? Behaviour::kServerError : Behaviour::kHealthy;
        std::this_thread::sleep_for(60ms);  // the outage flips faster than some polls complete
        CHECK(!client.GetTreatment("device", "f").empty());
    }

    service.version = 9;
    service.behaviour = Behaviour::kHealthy;
    CHECK(WaitUntil([&] { return client.GetTreatment("device", "f") == "v9"; }));
    factory.Destroy();
}
