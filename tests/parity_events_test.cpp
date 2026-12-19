// SDK events through the client_side::SplitFactory: handlers registered late, handler failures, and which key
// hears which kSdkUpdate (a membership change reaches only its key; a flag change reaches every key).

#include <algorithm>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

#include "check.hpp"
#include "parity_helpers.hpp"

using namespace std::chrono_literals;
using namespace split_test::parity;
using split::SdkEvent;

SPLIT_TEST(once_only_events_replay_to_a_handler_registered_after_they_fired) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    auto alice = factory.client();
    auto bob = factory.client("bob");
    CHECK(split_test::Ready(alice, 10s));
    CHECK(split_test::Ready(bob, 10s));
    Settle();

    // Both keys, registered after readiness: each handler is called once.
    Heard alice_heard, bob_heard;
    alice.On(SdkEvent::kSdkReady, alice_heard.Recorder());
    alice.On(SdkEvent::kSdkReadyFromCache, alice_heard.Recorder());
    bob.On(SdkEvent::kSdkReady, bob_heard.Recorder());
    bob.On(SdkEvent::kSdkReadyFromCache, bob_heard.Recorder());
    CHECK(WaitUntil([&] { return alice_heard.Total() == 2 && bob_heard.Total() == 2; }));
    Settle();
    CHECK_EQ(alice_heard.Count(SdkEvent::kSdkReady), std::size_t(1));
    CHECK_EQ(alice_heard.Count(SdkEvent::kSdkReadyFromCache), std::size_t(1));
    CHECK_EQ(bob_heard.Count(SdkEvent::kSdkReady), std::size_t(1));
    CHECK_EQ(bob_heard.Count(SdkEvent::kSdkReadyFromCache), std::size_t(1));
    // The replay carries the readiness metadata: no cache is configured here, so this was an initial load.
    for (const auto& e : alice_heard.Snapshot()) {
        CHECK(e.second.has_value());
        if (!e.second) continue;
        CHECK(e.second->initial_cache_load);
        CHECK(!e.second->last_update_timestamp.has_value());
    }

    // A second handler of the same event is kept too, and the replay goes to it alone: the first is not called
    // again.
    Heard second;
    alice.On(SdkEvent::kSdkReady, second.Recorder());
    CHECK(WaitUntil([&] { return second.Total() == 1; }));
    Settle();
    CHECK_EQ(second.Count(SdkEvent::kSdkReady), std::size_t(1));
    CHECK_EQ(alice_heard.Count(SdkEvent::kSdkReady), std::size_t(1));
    factory.Destroy();
}

SPLIT_TEST(several_handlers_of_one_event_run_in_order_and_a_throwing_one_does_not_stop_the_rest) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    auto alice = factory.client();
    auto bob = factory.client("bob");

    std::mutex mutex;
    std::vector<std::string> order;
    const auto note = [&](const std::string& name) {
        std::lock_guard<std::mutex> lock(mutex);
        order.push_back(name);
    };
    const auto snapshot = [&] {
        std::lock_guard<std::mutex> lock(mutex);
        return order;
    };
    // Registered before readiness: delivered when the event fires; the first one throws.
    alice.On(SdkEvent::kSdkReady, [&](SdkEvent, const split::EventMetadata*) {
        note("a1");
        throw std::runtime_error("handler failure");
    });
    alice.On(SdkEvent::kSdkReady, [&](SdkEvent, const split::EventMetadata*) { note("a2"); });
    alice.On(SdkEvent::kSdkReady, [&](SdkEvent, const split::EventMetadata*) { note("a3"); });
    // Another key keeps its own list.
    bob.On(SdkEvent::kSdkReady, [&](SdkEvent, const split::EventMetadata*) { note("b1"); });
    bob.On(SdkEvent::kSdkReady, [&](SdkEvent, const split::EventMetadata*) { note("b2"); });
    CHECK(WaitUntil([&] { return snapshot().size() == 5; }));
    Settle();
    {
        const auto heard = snapshot();
        CHECK_EQ(heard.size(), std::size_t(5));
        const auto position = [&](const std::string& name) {
            return std::find(heard.begin(), heard.end(), name) - heard.begin();
        };
        CHECK(position("a1") < position("a2") && position("a2") < position("a3"));
        CHECK(position("b1") < position("b2"));
    }
    CHECK(logs->Contains("Error running the SdkReady event handler"));
    // The handler is application code: its exception text may carry private data and is never logged.
    CHECK(!logs->Contains("handler failure"));

    // Several kSdkUpdate handlers hear every update, in order.
    Heard first_update, second_update;
    alice.On(SdkEvent::kSdkUpdate, first_update.Recorder());
    alice.On(SdkEvent::kSdkUpdate, second_update.Recorder());
    backend.ChangeFlag(20);
    CHECK(WaitUntil([&] { return first_update.Total() == 1 && second_update.Total() == 1; }));
    Settle();
    CHECK_EQ(first_update.Total(), std::size_t(1));
    CHECK_EQ(second_update.Total(), std::size_t(1));
    factory.Destroy();
}

SPLIT_TEST(sdk_update_does_not_replay_to_a_late_handler_but_is_delivered_afterwards) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    auto alice = factory.client();
    CHECK(split_test::Ready(alice, 10s));

    // An update happens (seen by an early handler on another event path: the flag itself changes).
    backend.ChangeFlag(20);
    CHECK(WaitUntil(
        [&] { return factory.manager().Split("vip") && factory.manager().Split("vip")->change_number == 20; }));
    Settle();

    Heard late;
    alice.On(SdkEvent::kSdkUpdate, late.Recorder());
    Settle();
    CHECK_EQ(late.Total(), std::size_t(0));

    backend.ChangeFlag(30);
    CHECK(WaitUntil([&] { return late.Count(SdkEvent::kSdkUpdate) == 1; }));
    const auto heard = late.Snapshot();
    CHECK(heard[0].second.has_value());
    factory.Destroy();
}

SPLIT_TEST(handlers_run_in_registration_order_and_a_throwing_handler_does_not_stop_the_others) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    auto alice = factory.client();
    auto bob = factory.client("bob");
    CHECK(split_test::Ready(alice, 10s));
    CHECK(split_test::Ready(bob, 10s));
    Settle();

    // The late handlers of one key replay in the order they were registered, and the first one throws.
    std::mutex mutex;
    std::vector<std::string> order;
    const auto note = [&](const std::string& name) {
        std::lock_guard<std::mutex> lock(mutex);
        order.push_back(name);
    };
    alice.On(SdkEvent::kSdkReadyFromCache, [&](SdkEvent, const split::EventMetadata*) {
        note("alice-from-cache");
        throw std::runtime_error("handler failure");
    });
    alice.On(SdkEvent::kSdkReady, [&](SdkEvent, const split::EventMetadata*) { note("alice-ready"); });
    // Another key's handler still runs, and so does the events thread afterwards.
    bob.On(SdkEvent::kSdkReady, [&](SdkEvent, const split::EventMetadata*) {
        note("bob-ready");
        throw 42;
    });
    Heard updates;
    bob.On(SdkEvent::kSdkUpdate, updates.Recorder());
    CHECK(WaitUntil([&] {
        std::lock_guard<std::mutex> lock(mutex);
        return order.size() == 3;
    }));
    {
        std::lock_guard<std::mutex> lock(mutex);
        CHECK((order == std::vector<std::string>{"alice-from-cache", "alice-ready", "bob-ready"}));
    }
    CHECK(logs->Contains("Error running the SdkReadyFromCache event handler"));
    CHECK(logs->Contains("Error running the SdkReady event handler"));

    // The events thread is alive: a later flag change still reaches a handler.
    backend.ChangeFlag(20);
    CHECK(WaitUntil([&] { return updates.Count(SdkEvent::kSdkUpdate) >= 1; }));
    factory.Destroy();
}

SPLIT_TEST(registering_a_handler_after_destroy_is_a_no_op) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    auto alice = factory.client();
    auto bob = factory.client("bob");
    CHECK(split_test::Ready(alice, 10s));
    CHECK(split_test::Ready(bob, 10s));
    factory.Destroy();

    Heard heard;
    alice.On(SdkEvent::kSdkReady, heard.Recorder());
    alice.On(SdkEvent::kSdkReadyFromCache, heard.Recorder());
    alice.On(SdkEvent::kSdkUpdate, heard.Recorder());
    bob.On(SdkEvent::kSdkReady, heard.Recorder());
    factory.client("carol").On(SdkEvent::kSdkReady, heard.Recorder());
    // A client that was destroyed on its own is the same.
    Backend other_backend;
    auto other = split::client_side::SplitFactory::Create("client-sdk-key", "alice", other_backend.Config(logs));
    auto other_bob = other.client("bob");
    CHECK(split_test::Ready(other_bob, 10s));
    other_bob.Destroy();
    other_bob.On(SdkEvent::kSdkReady, heard.Recorder());
    other.Destroy();
    Settle();
    CHECK_EQ(heard.Total(), std::size_t(0));
}

SPLIT_TEST(a_membership_change_updates_only_its_key_and_a_flag_change_updates_every_key) {
    Backend backend;
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    auto alice = factory.client();
    auto bob = factory.client("bob");
    Heard alice_heard, bob_heard;
    alice.On(SdkEvent::kSdkReady, alice_heard.Recorder());
    alice.On(SdkEvent::kSdkUpdate, alice_heard.Recorder());
    bob.On(SdkEvent::kSdkReady, bob_heard.Recorder());
    bob.On(SdkEvent::kSdkUpdate, bob_heard.Recorder());
    CHECK(WaitUntil(
        [&] { return alice_heard.Count(SdkEvent::kSdkReady) == 1 && bob_heard.Count(SdkEvent::kSdkReady) == 1; }));
    Settle();
    // Becoming ready is not an update.
    CHECK_EQ(alice_heard.Count(SdkEvent::kSdkUpdate), std::size_t(0));
    CHECK_EQ(bob_heard.Count(SdkEvent::kSdkUpdate), std::size_t(0));

    // Alice joins the segment: only alice hears it, as a segments update.
    backend.MakeVip("alice");
    CHECK(WaitUntil([&] { return alice_heard.Count(SdkEvent::kSdkUpdate) >= 1; }));
    Settle();
    CHECK_EQ(bob_heard.Count(SdkEvent::kSdkUpdate), std::size_t(0));
    CHECK_EQ(alice_heard.Count(SdkEvent::kSdkUpdate), std::size_t(1));
    {
        const auto events = alice_heard.Snapshot();
        const auto& update = events.back();
        CHECK(update.first == SdkEvent::kSdkUpdate);
        CHECK(update.second.has_value());
        if (update.second) {
            CHECK(update.second->type == split::EventMetadata::Type::kSegmentsUpdate);
            // Names are flag names only, and a segment change cannot tell which flags it touches: empty.
            CHECK(update.second->names.empty());
        }
    }
    CHECK_EQ(alice.GetTreatment("vip"), "on");
    CHECK_EQ(bob.GetTreatment("vip"), "off");

    // The flag changes: both keys hear it, as a flag update naming the flag.
    backend.ChangeFlag(20);
    CHECK(WaitUntil(
        [&] { return alice_heard.Count(SdkEvent::kSdkUpdate) >= 2 && bob_heard.Count(SdkEvent::kSdkUpdate) >= 1; }));
    for (Heard* heard : {&alice_heard, &bob_heard}) {
        const auto events = heard->Snapshot();
        const auto& update = events.back();
        CHECK(update.first == SdkEvent::kSdkUpdate);
        CHECK(update.second.has_value());
        if (update.second) {
            CHECK(update.second->type == split::EventMetadata::Type::kFlagUpdate);
            CHECK((update.second->names == std::set<std::string>{"vip"}));
        }
    }
    CHECK_EQ(alice_heard.Count(SdkEvent::kSdkReady), std::size_t(1));
    CHECK_EQ(bob_heard.Count(SdkEvent::kSdkReady), std::size_t(1));
    factory.Destroy();
}

SPLIT_TEST(a_key_hears_no_update_before_its_own_ready) {
    Backend backend;
    backend.Delay("slow", 1500);
    auto logs = std::make_shared<Logs>();
    auto factory = split::client_side::SplitFactory::Create("client-sdk-key", "alice", backend.Config(logs));
    auto alice = factory.client();
    Heard alice_heard;
    alice.On(SdkEvent::kSdkReady, alice_heard.Recorder());
    alice.On(SdkEvent::kSdkUpdate, alice_heard.Recorder());
    CHECK(WaitUntil([&] { return alice_heard.Count(SdkEvent::kSdkReady) == 1; }));

    auto slow = factory.client("slow");
    Heard slow_heard;
    slow.On(SdkEvent::kSdkReady, slow_heard.Recorder());
    slow.On(SdkEvent::kSdkUpdate, slow_heard.Recorder());

    // The flags change while the slow key is still loading its memberships: the ready key hears it, the other
    // key does not hear anything yet.
    backend.ChangeFlag(20);
    CHECK(WaitUntil([&] { return alice_heard.Count(SdkEvent::kSdkUpdate) >= 1; }));
    const bool slow_not_ready_yet = !slow.IsReady();
    const std::size_t heard_while_loading = slow_heard.Total();
    CHECK(slow_not_ready_yet);
    CHECK_EQ(heard_while_loading, std::size_t(0));

    // Its first event is kSdkReady.
    CHECK(WaitUntil([&] { return slow_heard.Count(SdkEvent::kSdkReady) == 1; }));
    const auto events = slow_heard.Snapshot();
    CHECK(events.front().first == SdkEvent::kSdkReady);
    CHECK_EQ(slow_heard.Count(SdkEvent::kSdkReady), std::size_t(1));
    factory.Destroy();
}
