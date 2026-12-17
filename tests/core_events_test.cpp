#include <vector>

#include "check.hpp"
#include "core/events.hpp"

// Which public events fire, and when, as the SDK reports readiness, a timeout, a cache load and
// definition updates.

using split::core::EventsManager;
using split::core::SdkEvent;
using split::core::SdkInternalEvent;

namespace {

using Events = std::vector<SdkEvent>;

}  // namespace

SPLIT_TEST(events_ready_fires_once_and_a_late_handler_is_called_at_once) {
    EventsManager manager;
    CHECK(!manager.RegisterHandler(SdkEvent::kSdkReady));
    // the same event cannot be registered twice
    CHECK(!manager.RegisterHandler(SdkEvent::kSdkReady));
    CHECK(manager.NotifyInternalEvent(SdkInternalEvent::kSdkReady) == Events{SdkEvent::kSdkReady});
    CHECK(manager.NotifyInternalEvent(SdkInternalEvent::kSdkReady).empty());
    manager.Unregister(SdkEvent::kSdkReady);
    // a handler added after readiness is told so, even when nobody listened when it happened
    EventsManager late;
    CHECK(late.NotifyInternalEvent(SdkInternalEvent::kSdkReady).empty());
    CHECK(late.RegisterHandler(SdkEvent::kSdkReady));
    CHECK(!late.RegisterHandler(SdkEvent::kSdkReady));
}

SPLIT_TEST(events_ready_from_cache_comes_first_when_no_cache_was_loaded) {
    EventsManager manager;
    manager.RegisterHandler(SdkEvent::kSdkReady);
    manager.RegisterHandler(SdkEvent::kSdkReadyFromCache);
    CHECK(manager.NotifyInternalEvent(SdkInternalEvent::kSdkReady) ==
          (Events{SdkEvent::kSdkReadyFromCache, SdkEvent::kSdkReady}));
    // and it does not fire again
    CHECK(manager.NotifyInternalEvent(SdkInternalEvent::kSdkReadyFromCache).empty());
    CHECK(manager.NotifyInternalEvent(SdkInternalEvent::kSdkReady).empty());
}

SPLIT_TEST(events_ready_from_cache_fires_when_the_cache_loads_and_not_again_at_ready) {
    EventsManager manager;
    manager.RegisterHandler(SdkEvent::kSdkReady);
    manager.RegisterHandler(SdkEvent::kSdkReadyFromCache);
    CHECK(manager.NotifyInternalEvent(SdkInternalEvent::kSdkReadyFromCache) == Events{SdkEvent::kSdkReadyFromCache});
    CHECK(manager.NotifyInternalEvent(SdkInternalEvent::kSdkReadyFromCache).empty());
    CHECK(manager.NotifyInternalEvent(SdkInternalEvent::kSdkReady) == Events{SdkEvent::kSdkReady});
    // a handler registered afterwards is called at once
    EventsManager other;
    CHECK(other.NotifyInternalEvent(SdkInternalEvent::kSdkReadyFromCache).empty());
    CHECK(other.RegisterHandler(SdkEvent::kSdkReadyFromCache));
}

SPLIT_TEST(events_update_needs_readiness_and_then_fires_every_time) {
    EventsManager manager;
    CHECK(!manager.RegisterHandler(SdkEvent::kSdkUpdate));
    for (SdkInternalEvent update : {SdkInternalEvent::kFlagsUpdated, SdkInternalEvent::kFlagKilledNotification,
                                    SdkInternalEvent::kSegmentsUpdated, SdkInternalEvent::kRuleBasedSegmentsUpdated}) {
        CHECK(manager.NotifyInternalEvent(update).empty());
    }
    // readiness itself is not an update, and neither is the cache load
    CHECK(manager.NotifyInternalEvent(SdkInternalEvent::kSdkReadyFromCache).empty());
    CHECK(manager.NotifyInternalEvent(SdkInternalEvent::kSdkReady).empty());
    for (int round = 0; round < 3; ++round) {
        for (SdkInternalEvent update :
             {SdkInternalEvent::kFlagsUpdated, SdkInternalEvent::kFlagKilledNotification,
              SdkInternalEvent::kSegmentsUpdated, SdkInternalEvent::kRuleBasedSegmentsUpdated}) {
            CHECK(manager.NotifyInternalEvent(update) == Events{SdkEvent::kSdkUpdate});
        }
    }
    // a handler never fires on registration
    CHECK(!manager.RegisterHandler(SdkEvent::kSdkUpdate));
    EventsManager registered_late;
    registered_late.NotifyInternalEvent(SdkInternalEvent::kSdkReady);
    CHECK(registered_late.NotifyInternalEvent(SdkInternalEvent::kFlagsUpdated).empty());
    CHECK(!registered_late.RegisterHandler(SdkEvent::kSdkUpdate));
    CHECK(registered_late.NotifyInternalEvent(SdkInternalEvent::kFlagsUpdated) == Events{SdkEvent::kSdkUpdate});
}

SPLIT_TEST(events_ready_without_a_handler_still_lets_updates_through) {
    EventsManager manager;
    manager.RegisterHandler(SdkEvent::kSdkUpdate);
    CHECK(manager.NotifyInternalEvent(SdkInternalEvent::kSdkReady).empty());
    CHECK(manager.NotifyInternalEvent(SdkInternalEvent::kFlagsUpdated) == Events{SdkEvent::kSdkUpdate});
}

SPLIT_TEST(events_timeout_fires_once_and_never_after_readiness) {
    EventsManager manager;
    manager.RegisterHandler(SdkEvent::kSdkReadyTimedOut);
    CHECK(manager.NotifyInternalEvent(SdkInternalEvent::kSdkReadyTimedOut) == Events{SdkEvent::kSdkReadyTimedOut});
    CHECK(manager.NotifyInternalEvent(SdkInternalEvent::kSdkReadyTimedOut).empty());

    EventsManager ready_first;
    ready_first.RegisterHandler(SdkEvent::kSdkReadyTimedOut);
    ready_first.NotifyInternalEvent(SdkInternalEvent::kSdkReady);
    CHECK(ready_first.NotifyInternalEvent(SdkInternalEvent::kSdkReadyTimedOut).empty());
    CHECK(!ready_first.RegisterHandler(SdkEvent::kSdkReadyTimedOut));
}

SPLIT_TEST(events_timeout_handler_added_late_is_called_only_if_the_sdk_never_became_ready) {
    EventsManager timed_out;
    CHECK(timed_out.NotifyInternalEvent(SdkInternalEvent::kSdkReadyTimedOut).empty());
    CHECK(timed_out.RegisterHandler(SdkEvent::kSdkReadyTimedOut));

    // timed out, then ready after all: the late handler is not told about the timeout
    EventsManager recovered;
    recovered.NotifyInternalEvent(SdkInternalEvent::kSdkReadyTimedOut);
    recovered.NotifyInternalEvent(SdkInternalEvent::kSdkReady);
    CHECK(!recovered.RegisterHandler(SdkEvent::kSdkReadyTimedOut));

    EventsManager never;
    CHECK(!never.RegisterHandler(SdkEvent::kSdkReadyTimedOut));
}

SPLIT_TEST(events_destroy_forgets_handlers_and_history) {
    EventsManager manager;
    manager.RegisterHandler(SdkEvent::kSdkReady);
    manager.RegisterHandler(SdkEvent::kSdkUpdate);
    manager.NotifyInternalEvent(SdkInternalEvent::kSdkReady);
    manager.Destroy();
    CHECK(manager.NotifyInternalEvent(SdkInternalEvent::kFlagsUpdated).empty());
    CHECK(!manager.RegisterHandler(SdkEvent::kSdkReady));
    // after destroy readiness starts over
    CHECK(manager.NotifyInternalEvent(SdkInternalEvent::kSdkReady) == Events{SdkEvent::kSdkReady});
}

SPLIT_TEST(events_unregister_stops_delivery_and_forgets_the_event) {
    EventsManager manager;
    manager.RegisterHandler(SdkEvent::kSdkReady);
    manager.RegisterHandler(SdkEvent::kSdkUpdate);
    manager.NotifyInternalEvent(SdkInternalEvent::kSdkReady);
    manager.Unregister(SdkEvent::kSdkUpdate);
    CHECK(manager.NotifyInternalEvent(SdkInternalEvent::kFlagsUpdated).empty());
    CHECK(!manager.RegisterHandler(SdkEvent::kSdkUpdate));
    CHECK(manager.NotifyInternalEvent(SdkInternalEvent::kFlagsUpdated) == Events{SdkEvent::kSdkUpdate});
}

SPLIT_TEST(events_replay_to_a_late_handler_is_decided_per_event_and_state) {
    EventsManager manager;
    manager.RegisterHandler(SdkEvent::kSdkReady);
    manager.RegisterHandler(SdkEvent::kSdkUpdate);
    manager.RegisterHandler(SdkEvent::kSdkReadyTimedOut);
    manager.RegisterHandler(SdkEvent::kSdkReadyFromCache);
    CHECK(!manager.ReplaysToLateHandler(SdkEvent::kSdkReady));
    CHECK(!manager.ReplaysToLateHandler(SdkEvent::kSdkReadyFromCache));
    manager.NotifyInternalEvent(SdkInternalEvent::kSdkReady);
    // Once fired, ready and ready-from-cache replay; update never does; the timeout is moot once ready.
    CHECK(manager.ReplaysToLateHandler(SdkEvent::kSdkReady));
    CHECK(manager.ReplaysToLateHandler(SdkEvent::kSdkReadyFromCache));
    CHECK(!manager.ReplaysToLateHandler(SdkEvent::kSdkUpdate));
    CHECK(!manager.ReplaysToLateHandler(SdkEvent::kSdkReadyTimedOut));

    EventsManager timed_out;
    timed_out.RegisterHandler(SdkEvent::kSdkReadyTimedOut);
    timed_out.NotifyInternalEvent(SdkInternalEvent::kSdkReadyTimedOut);
    CHECK(timed_out.ReplaysToLateHandler(SdkEvent::kSdkReadyTimedOut));
}
