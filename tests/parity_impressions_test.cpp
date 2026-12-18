// Impressions through the client_side::SplitFactory with several keys: the listener, the OPTIMIZED and
// DEBUG modes (deduplication is per key), and the NONE mode for a key that is not ready yet.

#include <string>

#include "check.hpp"
#include "parity_helpers.hpp"

using namespace std::chrono_literals;
using namespace split_test::parity;

namespace {

std::size_t PostedFor(const Posted& posted, const std::string& key) {
    std::size_t n = 0;
    for (const auto& i : posted.impressions) n += i.key == key ? 1 : 0;
    return n;
}

}  // namespace

SPLIT_TEST(debug_mode_sends_every_impression_attributed_to_its_own_key) {
    Backend backend;
    backend.MakeVip("alice");
    auto logs = std::make_shared<Logs>();
    Listened listened;
    split::client_side::Config config = backend.Config(logs, split::ImpressionsMode::kDebug);
    config.set_impression_listener(listened.Listener());
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    auto alice = factory.client();
    auto bob = factory.client("bob");
    CHECK(split_test::Ready(alice, 10s));
    CHECK(split_test::Ready(bob, 10s));

    const split::Attributes attributes{{"plan", std::string("gold")}};
    for (int i = 0; i < 3; ++i) CHECK_EQ(alice.GetTreatment("vip", attributes), "on");
    for (int i = 0; i < 2; ++i) CHECK_EQ(bob.GetTreatment("vip"), "off");

    CHECK(WaitUntil([&] { return listened.Count() == 5; }));
    const auto heard = listened.Snapshot();
    std::size_t alice_heard = 0, bob_heard = 0;
    for (const auto& d : heard) {
        if (d.impression.key_name == "alice") {
            ++alice_heard;
            CHECK_EQ(d.impression.treatment, "on");
            // The attributes of the call travel with the impression, and only with that call's.
            CHECK(d.attributes.has_value());
        } else if (d.impression.key_name == "bob") {
            ++bob_heard;
            CHECK_EQ(d.impression.treatment, "off");
            CHECK(!d.attributes.has_value());
        }
        CHECK_EQ(d.impression.feature, "vip");
        CHECK(d.impression.label == std::optional<std::string>("vip") ||
              d.impression.label == std::optional<std::string>("default rule"));
    }
    CHECK_EQ(alice_heard, std::size_t(3));
    CHECK_EQ(bob_heard, std::size_t(2));

    // DEBUG sends every one, per key, and no counts.
    CHECK(factory.client().Flush(5s));
    const auto posted = backend.Posts();
    CHECK_EQ(posted.impressions.size(), std::size_t(5));
    CHECK_EQ(PostedFor(posted, "alice"), std::size_t(3));
    CHECK_EQ(PostedFor(posted, "bob"), std::size_t(2));
    for (const auto& i : posted.impressions) CHECK_EQ(i.treatment, i.key == "alice" ? "on" : "off");
    CHECK(posted.counts.empty());
    CHECK(posted.unique_keys.empty());
    factory.Destroy();
}

SPLIT_TEST(optimized_mode_dedupes_per_key_and_counts_the_repeats) {
    Backend backend;
    backend.MakeVip("alice");
    backend.MakeVip("bob");
    auto logs = std::make_shared<Logs>();
    Listened listened;
    split::client_side::Config config = backend.Config(logs, split::ImpressionsMode::kOptimized);
    config.set_impression_listener(listened.Listener());
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    auto alice = factory.client();
    auto bob = factory.client("bob");
    CHECK(split_test::Ready(alice, 10s));
    CHECK(split_test::Ready(bob, 10s));

    // The same flag and treatment for two keys: the second key's first evaluation is not a repeat.
    for (int i = 0; i < 3; ++i) CHECK_EQ(alice.GetTreatment("vip"), "on");
    for (int i = 0; i < 2; ++i) CHECK_EQ(bob.GetTreatment("vip"), "on");

    // The listener hears every evaluation, with the time of the previous one of the same key.
    CHECK(WaitUntil([&] { return listened.Count() == 5; }));
    std::map<std::string, std::vector<bool>> repeat_of;  // key -> was a repeat, in order
    for (const auto& d : listened.Snapshot()) {
        repeat_of[d.impression.key_name].push_back(d.impression.previous_time.has_value());
    }
    CHECK((repeat_of["alice"] == std::vector<bool>{false, true, true}));
    CHECK((repeat_of["bob"] == std::vector<bool>{false, true}));

    // One impression per key is sent; the three repeats are counted for the flag.
    CHECK(factory.client().Flush(5s));
    const auto posted = backend.Posts();
    CHECK_EQ(posted.impressions.size(), std::size_t(2));
    CHECK_EQ(PostedFor(posted, "alice"), std::size_t(1));
    CHECK_EQ(PostedFor(posted, "bob"), std::size_t(1));
    CHECK_EQ(posted.counts.count("vip"), std::size_t(1));
    CHECK_EQ(posted.counts.count("vip") ? posted.counts.at("vip") : 0, std::int64_t(3));
    CHECK(posted.unique_keys.empty());
    factory.Destroy();
}

SPLIT_TEST(optimized_mode_treats_a_changed_treatment_of_a_key_as_a_new_impression) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    split::client_side::Config config = backend.Config(logs, split::ImpressionsMode::kOptimized);
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    auto alice = factory.client();
    CHECK(split_test::Ready(alice, 10s));

    CHECK_EQ(alice.GetTreatment("vip"), "off");
    CHECK_EQ(alice.GetTreatment("vip"), "off");
    backend.MakeVip("alice");
    CHECK(WaitUntil([&] { return alice.GetTreatment("vip") == "on"; }));
    CHECK(factory.client().Flush(5s));
    const auto posted = backend.Posts();
    // "off" once, then "on" once (a different treatment is not a repeat); the other "off" evaluations were counted.
    std::map<std::string, int> sent;
    for (const auto& i : posted.impressions) ++sent[i.treatment];
    CHECK_EQ(sent["off"], 1);
    CHECK_EQ(sent["on"], 1);
    CHECK(posted.counts.count("vip") == 1 && posted.counts.at("vip") >= 1);
    factory.Destroy();
}

SPLIT_TEST(none_mode_not_ready_key_sends_no_impression_but_counts_and_tracks_its_unique_key) {
    Backend backend;
    backend.MakeVip("alice");
    backend.MakeVip("slow");
    backend.Delay("slow", 1500);
    auto logs = std::make_shared<Logs>();
    Listened listened;
    split::client_side::Config config = backend.Config(logs, split::ImpressionsMode::kNone);
    config.set_impression_listener(listened.Listener());
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", config);
    CHECK(split_test::Ready(factory, 10s));
    auto slow = factory.client("slow");
    CHECK(!slow.IsReady());

    // A not-ready evaluation: control, and the listener hears an impression labeled "not ready".
    const auto before = split::detail::DetailsAccess::Get(slow, "vip");
    CHECK_EQ(before.treatment, "control");
    CHECK(before.label == std::optional<std::string>("not ready"));
    CHECK_EQ(factory.client().GetTreatment("vip"), "on");
    CHECK(WaitUntil([&] { return listened.Count() == 2; }));

    // What the code does in NONE mode: no impression is queued or sent, not even for a not-ready key (so the
    // "not ready" impression never reaches Harness), while the evaluation is counted and the key is tracked as
    // a unique key of the flag. Both therefore include the control evaluation of a key that was not ready.
    CHECK(factory.client().Flush(5s));
    auto posted = backend.Posts();
    CHECK(posted.impressions.empty());
    CHECK_EQ(backend.Requests("/testImpressions/bulk"), std::size_t(0));
    CHECK_EQ(posted.counts.count("vip") ? posted.counts.at("vip") : 0, std::int64_t(2));
    CHECK((posted.unique_keys["slow"] == std::set<std::string>{"vip"}));
    CHECK((posted.unique_keys["alice"] == std::set<std::string>{"vip"}));

    // Once the key is ready its evaluations behave the same way: still no impressions.
    CHECK(split_test::Ready(slow, 10s));
    CHECK_EQ(slow.GetTreatment("vip"), "on");
    CHECK(factory.client().Flush(5s));
    posted = backend.Posts();
    CHECK(posted.impressions.empty());
    CHECK_EQ(posted.counts.count("vip") ? posted.counts.at("vip") : 0, std::int64_t(3));
    factory.Destroy();
}
