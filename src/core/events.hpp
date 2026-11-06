#ifndef SPLIT_CORE_EVENTS_HPP_
#define SPLIT_CORE_EVENTS_HPP_

#include <map>
#include <set>
#include <vector>

namespace split::core {

// SDK events state machine, ported from `events.rs` (Python `events/events_manager.py` with the
// rules of `events/events_manager_config.py`). It decides which public events fire; the SDK
// owns the handlers and delivers them.

// kSdkReadyFromCache fires once, when a persisted copy of the definitions was loaded (client-side
// device cache) or, when there is none, together with and before kSdkReady.
enum class SdkEvent { kSdkReady, kSdkReadyTimedOut, kSdkUpdate, kSdkReadyFromCache };

enum class SdkInternalEvent {
    kSdkReady,
    // The readiness wait expired before the SDK became ready.
    kSdkReadyTimedOut,
    // Definitions were loaded from the persisted cache; the network sync has not finished.
    kSdkReadyFromCache,
    kFlagsUpdated,
    kFlagKilledNotification,
    kSegmentsUpdated,
    kRuleBasedSegmentsUpdated,
};

class EventsManager {
public:
    // Registers a handler. Returns true when it must be called right away (SDK_READY already
    // fired). A second registration for the same event is ignored and returns false.
    bool RegisterHandler(SdkEvent event);
    void Unregister(SdkEvent event);
    // Records an internal event and returns the public events whose handlers must be called.
    std::vector<SdkEvent> NotifyInternalEvent(SdkInternalEvent internal);
    void Destroy();

private:
    struct Subscription {
        bool triggered = false;
        bool has_handler = false;
    };

    bool Triggered(SdkEvent event) const;
    bool WithinLimit(SdkEvent event) const;
    bool PrerequisitesMet(SdkEvent event) const;
    std::vector<SdkEvent> Applicable(SdkInternalEvent internal) const;

    std::map<SdkEvent, Subscription> subscriptions_;
    std::set<SdkInternalEvent> internal_status_;
};

}  // namespace split::core

#endif
