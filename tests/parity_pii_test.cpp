// Personal data in the SDK's logs: a client-side factory serves device and user identifiers, so no log line may
// carry a matching key, a bucketing key or an attribute or property value. The logs are captured at every level
// (DEBUG included) from creation to destroy.

#include <string>
#include <vector>

#include "check.hpp"
#include "parity_helpers.hpp"

using namespace std::chrono_literals;
using namespace split_test::parity;

namespace {

const std::string kMatching = "pii-match-7f3a9c";
const std::string kBucketing = "pii-bucket-4b8d21";
const std::string kSecond = "pii-second-5d0e44";
const std::string kUnserved = "pii-unserved-aa1190";
const std::string kThird = "pii-third-0c6d77";
const std::string kAttribute = "pii-attr-value-91ce02";
const std::string kProperty = "pii-prop-value-3e7a58";

// Runs a client-side factory through readiness, evaluation, tracking, updates, invalid and unserved keys and
// destroy, and returns every log line.
std::vector<std::pair<split::LogLevel, std::string>> RunAndCollect() {
    Backend backend;
    backend.MakeVip(kMatching);
    auto logs = std::make_shared<Logs>();
    Listened listened;
    split::client_side::Config config = backend.Config(logs, split::ImpressionsMode::kOptimized);
    config.impression_listener = listened.Listener();
    auto factory =
        split::client_side::SplitFactory::Create("client-sdk-key", split::Key(kMatching, kBucketing), config);
    auto first = factory.client();
    Heard heard;
    first.On(split::SdkEvent::kSdkReady, heard.Recorder());
    first.On(split::SdkEvent::kSdkReadyFromCache, heard.Recorder());
    first.On(split::SdkEvent::kSdkUpdate, heard.Recorder());
    CHECK(first.WaitUntilReady(10s));
    auto second = factory.client(kSecond);
    CHECK(second.WaitUntilReady(10s));

    const split::Attributes attributes{{"plan", kAttribute}, {"groups", std::vector<std::string>{kAttribute}}};
    const split::Properties properties{{"note", kProperty}};
    const split::EvaluationOptions options{properties};
    first.GetTreatment("vip", &attributes, &options);
    first.GetTreatmentDetails("vip", &attributes);
    first.GetTreatments({"vip", "missing"}, &attributes);
    first.GetTreatmentsByFlagSet("set", &attributes);
    second.GetTreatment("vip", &attributes);
    first.Track("user", "checkout", 3.0, &properties);
    second.Track("user", "checkout", std::nullopt, &properties);
    first.Track("", "checkout");
    first.GetTreatment("", &attributes);

    // A key the factory does not serve, an invalid one, and a client destroyed on its own.
    static_cast<const split::Factory&>(factory).client().GetTreatment(kUnserved, "vip", &attributes);
    static_cast<const split::Factory&>(factory).client().Track(kUnserved, "user", "checkout");
    factory.client("");
    auto third = factory.client(kThird);
    third.GetTreatment("vip", &attributes);  // probably not ready: an evaluation before readiness is logged
    third.Destroy();

    // Both keys hear an update, and the first key's memberships change.
    backend.ChangeFlag(20);
    backend.MakeVip(kSecond);
    CHECK(WaitUntil([&] { return heard.Count(split::SdkEvent::kSdkUpdate) >= 1; }));
    CHECK(WaitUntil([&] { return second.GetTreatment("vip") == "on"; }));
    CHECK(factory.client().Flush(5s));
    factory.Destroy();
    return logs->Snapshot();
}

}  // namespace

SPLIT_TEST(logs_never_carry_a_bucketing_key_an_attribute_or_a_property_value) {
    const auto lines = RunAndCollect();
    CHECK(lines.size() > 5);  // DEBUG and INFO lines were captured, not just warnings
    bool saw_debug = false;
    for (const auto& [level, line] : lines) {
        saw_debug = saw_debug || level == split::LogLevel::kDebug;
        CHECK(line.find(kBucketing) == std::string::npos);
        CHECK(line.find(kAttribute) == std::string::npos);
        CHECK(line.find(kProperty) == std::string::npos);
    }
    CHECK(saw_debug);
}

// The memberships URL names the key in its path; the HTTP layer logs it as "GET target-scoped resource" instead.
SPLIT_TEST(logs_never_carry_a_matching_key_at_any_level) {
    const auto lines = RunAndCollect();
    const std::vector<std::string> keys{kMatching, kSecond, kUnserved, kThird};
    for (const auto& [level, line] : lines) {
        for (const auto& key : keys) CHECK(line.find(key) == std::string::npos);
    }
    // The requests were logged, so the check above looked at the lines that could have leaked.
    bool saw_request = false;
    for (const auto& line : lines) saw_request = saw_request || line.second.find("GET ") == 0;
    CHECK(saw_request);
}
