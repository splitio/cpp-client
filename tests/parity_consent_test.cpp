// User consent through the client_side::SplitFactory, with two keys: what is recorded, what is sent and when,
// what the impression listener hears, and that telemetry (which holds no user data) is always sent.

#include <string>

#include "check.hpp"
#include "parity_helpers.hpp"

using namespace std::chrono_literals;
using namespace split_test::parity;

namespace {

// A factory serving alice, with bob started and ready, recording into `listened`.
struct Setup {
    Backend backend;
    std::shared_ptr<Logs> logs = std::make_shared<Logs>();
    Listened listened;

    split::client_side::SplitFactory Start(split::UserConsent consent) {
        backend.MakeVip("alice");
        split::client_side::Config config = backend.Config(logs);
        config.set_user_consent(consent);
        config.set_impression_listener(listened.Listener());
        auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
        CHECK(split_test::Ready(factory, 10s));
        CHECK(split_test::Ready(factory.client("bob"), 10s));
        return factory;
    }
};

}  // namespace

SPLIT_TEST(consent_unknown_records_but_sends_nothing_until_granted_for_every_key) {
    Setup s;
    auto factory = s.Start(split::UserConsent::kUnknown);
    auto alice = factory.client();
    auto bob = factory.client("bob");
    CHECK(factory.user_consent() == split::UserConsent::kUnknown);

    CHECK_EQ(alice.GetTreatment("vip"), "on");
    CHECK_EQ(bob.GetTreatment("vip"), "off");
    CHECK(alice.Track("user", "checkout"));
    CHECK(bob.Track("user", "checkout"));

    // Recorded (Track accepted them) but held: a flush reports data waiting, and nothing leaves the device.
    CHECK(!factory.client().Flush(2s));
    Settle();
    auto posted = s.backend.Posts();
    CHECK(posted.impressions.empty());
    CHECK_EQ(posted.events, std::size_t(0));
    CHECK(posted.unique_keys.empty());
    CHECK(posted.counts.empty());
    CHECK_EQ(s.backend.Requests("/testImpressions/bulk"), std::size_t(0));
    // While Unknown the listener still hears every impression.
    CHECK(WaitUntil([&] { return s.listened.Count() == 2; }));
    // Telemetry holds no user data: the init-config post went out at start.
    CHECK(WaitUntil([&] { return s.backend.Requests("/v1/metrics/config") >= 1; }));

    // Granting sends the retained batch, with each key's own impressions and events.
    factory.SetUserConsent(split::UserConsent::kGranted);
    CHECK(factory.user_consent() == split::UserConsent::kGranted);
    CHECK(WaitUntil([&] {
        const auto p = s.backend.Posts();
        return p.impressions.size() == 2 && p.events == 2;
    }));
    posted = s.backend.Posts();
    std::map<std::string, std::string> treatment_of;
    for (const auto& i : posted.impressions) treatment_of[i.key] = i.treatment;
    CHECK((treatment_of == std::map<std::string, std::string>{{"alice", "on"}, {"bob", "off"}}));
    CHECK((posted.event_keys == std::set<std::string>{"alice", "bob"}));
    CHECK(factory.client().Flush(5s));

    // Granted cannot go back to Unknown: the call is ignored with a warning and the status and delivery are
    // unchanged: the new impression and event are sent.
    factory.SetUserConsent(split::UserConsent::kUnknown);
    CHECK(factory.user_consent() == split::UserConsent::kGranted);
    CHECK(s.logs->Contains("cannot go back to UNKNOWN"));
    CHECK_EQ(alice.GetTreatment("vip"), "on");
    CHECK(alice.Track("user", "again"));
    CHECK(factory.client().Flush(5s));
    factory.Destroy();
    posted = s.backend.Posts();
    CHECK_EQ(posted.impressions.size(), std::size_t(3));
    CHECK_EQ(posted.events, std::size_t(3));
    // Telemetry is still sent at destroy.
    CHECK(s.backend.Requests("/v1/metrics/usage") >= 1);
}

SPLIT_TEST(consent_declined_drops_what_was_queued_and_stops_recording_for_every_key) {
    Setup s;
    auto factory = s.Start(split::UserConsent::kGranted);
    auto alice = factory.client();
    auto bob = factory.client("bob");

    // Queued while granted; delivery is far away.
    CHECK_EQ(alice.GetTreatment("vip"), "on");
    CHECK(bob.Track("user", "checkout"));
    CHECK(WaitUntil([&] { return s.listened.Count() == 1; }));

    factory.SetUserConsent(split::UserConsent::kDeclined);
    CHECK(factory.user_consent() == split::UserConsent::kDeclined);
    // Declined cannot go back to Unknown: ignored with a warning, the status stays Declined.
    factory.SetUserConsent(split::UserConsent::kUnknown);
    CHECK(factory.user_consent() == split::UserConsent::kDeclined);
    CHECK(s.logs->Contains("cannot go back to UNKNOWN"));
    // Evaluation still works; tracking is refused; the impression listener hears nothing while Declined.
    CHECK_EQ(alice.GetTreatment("vip"), "on");
    CHECK_EQ(bob.GetTreatment("vip"), "off");
    CHECK(!alice.Track("user", "checkout"));
    CHECK(!bob.Track("user", "checkout"));
    Settle();
    CHECK_EQ(s.listened.Count(), std::size_t(1));

    // Nothing is waiting, so the flush has nothing to hold back, and nothing was sent.
    CHECK(factory.client().Flush(5s));
    auto posted = s.backend.Posts();
    CHECK(posted.impressions.empty());
    CHECK_EQ(posted.events, std::size_t(0));
    CHECK(posted.unique_keys.empty());
    CHECK(posted.counts.empty());

    // Granting records from then on; what was dropped does not come back.
    factory.SetUserConsent(split::UserConsent::kGranted);
    CHECK_EQ(bob.GetTreatment("vip"), "off");
    // Granted again, the listener hears from then on (bob's impression, after alice's from before).
    CHECK(WaitUntil([&] { return s.listened.Count() == 2; }));
    CHECK_EQ(s.listened.Snapshot()[1].impression.key_name, "bob");
    CHECK(factory.client().Flush(5s));
    posted = s.backend.Posts();
    CHECK_EQ(posted.impressions.size(), std::size_t(1));
    CHECK_EQ(posted.impressions.empty() ? "" : posted.impressions[0].key, "bob");
    CHECK_EQ(posted.events, std::size_t(0));
    factory.Destroy();
    CHECK_EQ(s.backend.Posts().impressions.size(), std::size_t(1));
}

SPLIT_TEST(consent_declined_from_the_start_sends_no_user_data_but_still_sends_telemetry) {
    Setup s;
    auto factory = s.Start(split::UserConsent::kDeclined);
    auto bob = factory.client("bob");
    CHECK(factory.user_consent() == split::UserConsent::kDeclined);
    CHECK_EQ(factory.client().GetTreatment("vip"), "on");
    CHECK_EQ(bob.GetTreatment("vip"), "off");
    CHECK(!bob.Track("user", "checkout"));
    Settle();
    CHECK_EQ(s.listened.Count(), std::size_t(0));
    CHECK(factory.client().Flush(5s));
    CHECK(WaitUntil([&] { return s.backend.Requests("/v1/metrics/config") >= 1; }));
    factory.Destroy();

    const auto posted = s.backend.Posts();
    CHECK(posted.impressions.empty());
    CHECK_EQ(posted.events, std::size_t(0));
    CHECK(posted.unique_keys.empty());
    CHECK(posted.counts.empty());
    CHECK(s.backend.Requests("/v1/metrics/usage") >= 1);
}

SPLIT_TEST(consent_unknown_then_declined_discards_the_retained_batch_for_good) {
    Setup s;
    auto factory = s.Start(split::UserConsent::kUnknown);
    auto bob = factory.client("bob");
    CHECK_EQ(factory.client().GetTreatment("vip"), "on");
    CHECK_EQ(bob.GetTreatment("vip"), "off");
    CHECK(bob.Track("user", "checkout"));
    CHECK(!factory.client().Flush(1s));

    factory.SetUserConsent(split::UserConsent::kDeclined);
    // Declining discards the retained batch, so there is nothing left to hold back or to send.
    CHECK(factory.client().Flush(5s));
    factory.SetUserConsent(split::UserConsent::kGranted);
    CHECK(factory.client().Flush(5s));
    Settle();
    const auto posted = s.backend.Posts();
    CHECK(posted.impressions.empty());
    CHECK_EQ(posted.events, std::size_t(0));
    CHECK(posted.unique_keys.empty());
    CHECK(posted.counts.empty());
    factory.Destroy();
}
