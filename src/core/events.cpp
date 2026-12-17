#include "core/events.hpp"

#include <algorithm>
#include <array>
#include <optional>

namespace split::core {

namespace {

// Evaluation order: prerequisites first.
constexpr std::array<SdkEvent, 2> kEvaluationOrder = {SdkEvent::kSdkReady, SdkEvent::kSdkUpdate};

std::optional<SdkEvent> RequireAny(SdkInternalEvent event) {
    if (event == SdkInternalEvent::kSdkReady || event == SdkInternalEvent::kSdkReadyTimedOut ||
        event == SdkInternalEvent::kSdkReadyFromCache) {
        return std::nullopt;
    }
    return SdkEvent::kSdkUpdate;
}

std::optional<SdkEvent> MakePrerequisite(SdkEvent event) {
    if (event == SdkEvent::kSdkUpdate) return SdkEvent::kSdkReady;
    return std::nullopt;
}

// SDK_READY and SDK_READY_TIMED_OUT fire at most once; SDK_UPDATE has no limit.
bool FiresOnce(SdkEvent event) { return event != SdkEvent::kSdkUpdate; }

}  // namespace

bool EventsManager::Triggered(SdkEvent event) const {
    const auto it = subscriptions_.find(event);
    return it != subscriptions_.end() && it->second.triggered;
}

bool EventsManager::WithinLimit(SdkEvent event) const { return !FiresOnce(event) || !Triggered(event); }

bool EventsManager::PrerequisitesMet(SdkEvent event) const {
    const auto p = MakePrerequisite(event);
    return !p || Triggered(*p);
}

bool EventsManager::ReplaysToLateHandler(SdkEvent event) const {
    switch (event) {
        case SdkEvent::kSdkReady: return Triggered(event);
        case SdkEvent::kSdkReadyTimedOut: return Triggered(event) && !Triggered(SdkEvent::kSdkReady);
        case SdkEvent::kSdkUpdate: return false;
        case SdkEvent::kSdkReadyFromCache: return Triggered(event);
    }
    return false;
}

bool EventsManager::RegisterHandler(SdkEvent event) {
    const auto it = subscriptions_.find(event);
    if (it != subscriptions_.end() && it->second.has_handler) return false;
    const bool fire_now = ReplaysToLateHandler(event);
    subscriptions_[event] = Subscription{fire_now, true};
    return fire_now;
}

void EventsManager::Unregister(SdkEvent event) { subscriptions_.erase(event); }

std::vector<SdkEvent> EventsManager::Applicable(SdkInternalEvent internal) const {
    std::vector<SdkEvent> events;
    if (const auto event = RequireAny(internal)) {
        if (WithinLimit(*event) && PrerequisitesMet(*event)) events.push_back(*event);
    }
    const SdkEvent ready = SdkEvent::kSdkReady;
    if (internal_status_.count(SdkInternalEvent::kSdkReady) > 0 && PrerequisitesMet(ready) && WithinLimit(ready)) {
        events.push_back(ready);
    }
    return events;
}

std::vector<SdkEvent> EventsManager::NotifyInternalEvent(SdkInternalEvent internal) {
    if (internal == SdkInternalEvent::kSdkReadyTimedOut) {
        const SdkEvent event = SdkEvent::kSdkReadyTimedOut;
        if (Triggered(SdkEvent::kSdkReady) || Triggered(event)) return {};
        Subscription& sub = subscriptions_[event];
        sub.triggered = true;
        if (sub.has_handler) return {event};
        return {};
    }
    if (internal == SdkInternalEvent::kSdkReadyFromCache) {
        const SdkEvent event = SdkEvent::kSdkReadyFromCache;
        if (Triggered(event)) return {};
        Subscription& sub = subscriptions_[event];
        sub.triggered = true;
        if (sub.has_handler) return {event};
        return {};
    }
    internal_status_.insert(internal);
    std::vector<SdkEvent> fire;
    if (internal == SdkInternalEvent::kSdkReady && !Triggered(SdkEvent::kSdkReadyFromCache)) {
        // No cache was loaded: the cache event fires with readiness, before it.
        Subscription& sub = subscriptions_[SdkEvent::kSdkReadyFromCache];
        sub.triggered = true;
        if (sub.has_handler) fire.push_back(SdkEvent::kSdkReadyFromCache);
    }
    for (const SdkEvent event : kEvaluationOrder) {
        const auto events = Applicable(internal);
        if (std::find(events.begin(), events.end(), event) == events.end()) continue;
        const auto it = subscriptions_.find(event);
        if (it != subscriptions_.end() && it->second.has_handler) {
            it->second.triggered = true;
            fire.push_back(event);
        } else if (event == SdkEvent::kSdkReady) {
            subscriptions_[event] = Subscription{true, false};
        }
    }
    return fire;
}

void EventsManager::Destroy() {
    subscriptions_.clear();
    internal_status_.clear();
}

}  // namespace split::core
