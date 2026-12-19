#include "sdk/dispatcher.hpp"

#include <condition_variable>
#include <deque>
#include <exception>
#include <map>
#include <mutex>
#include <variant>

#include "runtime/thread_start.hpp"

namespace split::detail {

namespace {

struct Internal {
    core::SdkInternalEvent event;
    std::optional<EventMetadata> metadata;
    // The scope that hears it; every scope when empty.
    std::optional<std::string> scope;
};
struct Register {
    std::string scope;
    SdkEvent event;
    EventHandler handler;
};
struct OpenScope {
    std::string scope;
};
struct CloseScope {
    std::string scope;
};
struct Impressions {
    std::vector<core::Impression> impressions;
    std::optional<Attributes> attributes;
};
using Control = std::variant<Internal, Register, OpenScope, CloseScope>;

core::SdkEvent ToCore(SdkEvent e) {
    switch (e) {
        case SdkEvent::kSdkReady: return core::SdkEvent::kSdkReady;
        case SdkEvent::kSdkReadyTimedOut: return core::SdkEvent::kSdkReadyTimedOut;
        case SdkEvent::kSdkUpdate: return core::SdkEvent::kSdkUpdate;
        case SdkEvent::kSdkReadyFromCache: return core::SdkEvent::kSdkReadyFromCache;
    }
    return core::SdkEvent::kSdkReady;
}

SdkEvent FromCore(core::SdkEvent e) {
    switch (e) {
        case core::SdkEvent::kSdkReady: return SdkEvent::kSdkReady;
        case core::SdkEvent::kSdkReadyTimedOut: return SdkEvent::kSdkReadyTimedOut;
        case core::SdkEvent::kSdkUpdate: return SdkEvent::kSdkUpdate;
        case core::SdkEvent::kSdkReadyFromCache: return SdkEvent::kSdkReadyFromCache;
    }
    return SdkEvent::kSdkReady;
}

const char* EventName(SdkEvent e) {
    switch (e) {
        case SdkEvent::kSdkReady: return "SdkReady";
        case SdkEvent::kSdkReadyTimedOut: return "SdkReadyTimedOut";
        case SdkEvent::kSdkUpdate: return "SdkUpdate";
        case SdkEvent::kSdkReadyFromCache: return "SdkReadyFromCache";
    }
    return "";
}

Impression ToPublic(core::Impression i) {
    return Impression{std::move(i.key_name),
                      std::move(i.feature),
                      std::move(i.treatment),
                      std::move(i.label),
                      i.change_number,
                      std::move(i.bucketing_key),
                      i.time,
                      i.previous_time,
                      std::move(i.properties)};
}

}  // namespace

struct Dispatcher::State {
    explicit State(std::size_t cap) : capacity(cap) {}

    std::mutex mutex;
    std::condition_variable signal;
    std::deque<Control> control;
    std::deque<Impressions> impressions;
    std::size_t impression_count = 0;
    std::size_t capacity;
    // Set by stop: later sends are dropped and the loop exits once both lanes are empty.
    bool stopped = false;
    bool done = false;
    std::condition_variable finished;

    // One set of readiness state and handlers per scope; the scope "" always exists. A client-side SDK
    // serving several keys has one scope per key. Touched by the events thread only, except
    // `has_listener`, which never changes.
    struct Scope {
        core::EventsManager manager;
        // Every handler of an event, in registration order.
        std::map<SdkEvent, std::vector<EventHandler>> handlers;
        // What kSdkReady and kSdkReadyFromCache carry for this scope, kept so a late handler's replay gets it too.
        // The cache event falls back to the ready one: with no cache it fires together with, and before, kSdkReady.
        std::optional<EventMetadata> ready_metadata;
        std::optional<EventMetadata> cache_metadata;
        bool timeout_fired = false;
    };
    std::map<std::string, Scope> scopes;
    ImpressionListener listener;
    bool has_listener = false;
    std::string instance_id;
    std::string sdk_version;
    runtime::Logger logger;

    // Listener-lane drop episode, guarded by `mutex`.
    bool episode_active = false;
    std::uint64_t episode_dropped = 0;
    std::uint64_t drops = 0;
    bool abandoned = false;

    void PushControl(Control message) {
        std::lock_guard<std::mutex> lock(mutex);
        if (stopped) return;
        control.push_back(std::move(message));
        signal.notify_one();
    }

    // One handler; a throwing handler is logged and never stops the others.
    void Invoke(const EventHandler& handler, SdkEvent event, const EventMetadata* metadata) {
        try {
            handler(event, metadata);
        } catch (...) {
            // The handler is application code: its exception text may quote keys or attributes, so it is not logged.
            logger.Error(std::string("Error running the ") + EventName(event) +
                         " event handler: it threw an exception; the other handlers still run.");
        }
    }

    // The metadata an event carries: the update's own, or what this scope recorded for the readiness events.
    static const EventMetadata* MetadataFor(const Scope& scope, SdkEvent event,
                                            const std::optional<EventMetadata>& update) {
        switch (event) {
            case SdkEvent::kSdkUpdate: return update ? &*update : nullptr;
            case SdkEvent::kSdkReady: return scope.ready_metadata ? &*scope.ready_metadata : nullptr;
            case SdkEvent::kSdkReadyFromCache:
                if (scope.cache_metadata) return &*scope.cache_metadata;
                return scope.ready_metadata ? &*scope.ready_metadata : nullptr;
            case SdkEvent::kSdkReadyTimedOut: return nullptr;
        }
        return nullptr;
    }

    // Every handler of the event, in registration order. They only change on this thread, between messages.
    void DeliverEvent(Scope& scope, SdkEvent event, const std::optional<EventMetadata>& update) {
        const auto it = scope.handlers.find(event);
        if (it == scope.handlers.end()) return;
        const EventMetadata* metadata = MetadataFor(scope, event, update);
        for (const auto& handler : it->second) Invoke(handler, event, metadata);
    }

    void Notify(Scope& scope, const Internal& internal) {
        if (internal.metadata && internal.event == core::SdkInternalEvent::kSdkReady) {
            scope.ready_metadata = internal.metadata;
        } else if (internal.metadata && internal.event == core::SdkInternalEvent::kSdkReadyFromCache) {
            scope.cache_metadata = internal.metadata;
        }
        for (auto e : scope.manager.NotifyInternalEvent(internal.event)) {
            DeliverEvent(scope, FromCore(e), internal.metadata);
        }
        if (internal.event == core::SdkInternalEvent::kSdkReadyTimedOut &&
            scope.manager.ReplaysToLateHandler(core::SdkEvent::kSdkReadyTimedOut)) {
            scope.timeout_fired = true;
        }
    }

    void Handle(Control& message) {
        if (auto* internal = std::get_if<Internal>(&message)) {
            if (!internal->scope) {
                for (auto& entry : scopes) Notify(entry.second, *internal);
            } else if (auto it = scopes.find(*internal->scope); it != scopes.end()) {
                Notify(it->second, *internal);
            }
            return;
        }
        if (auto* add = std::get_if<OpenScope>(&message)) {
            scopes.try_emplace(add->scope);
            return;
        }
        if (auto* remove = std::get_if<CloseScope>(&message)) {
            // The handlers may hold SDK handles, so they are released here, on the events thread.
            auto dropped = scopes.find(remove->scope);
            if (dropped == scopes.end()) return;
            // Client destruction completes Dart's pending timeout future even after READY, but an
            // already-delivered timeout is not delivered twice.
            if (!dropped->second.timeout_fired) {
                DeliverEvent(dropped->second, SdkEvent::kSdkReadyTimedOut, std::nullopt);
            }
            Scope gone = std::move(dropped->second);
            scopes.erase(dropped);
            gone.manager.Destroy();
            return;
        }
        auto& reg = std::get<Register>(message);
        const auto it = scopes.find(reg.scope);
        if (it == scopes.end()) return;
        Scope& scope = it->second;
        auto& handlers = scope.handlers[reg.event];
        const bool first = handlers.empty();
        handlers.push_back(std::move(reg.handler));
        // The manager holds one subscription per event; a later handler asks it whether the event is replayed.
        const core::SdkEvent core_event = ToCore(reg.event);
        const bool replay =
            first ? scope.manager.RegisterHandler(core_event) : scope.manager.ReplaysToLateHandler(core_event);
        // Only the new handler hears the replay: the earlier ones were called when the event happened.
        if (replay) Invoke(handlers.back(), reg.event, MetadataFor(scope, reg.event, std::nullopt));
    }

    void Handle(Impressions& message) {
        if (!listener) return;
        for (auto& impression : message.impressions) {
            ImpressionData data{ToPublic(std::move(impression)), message.attributes, instance_id, sdk_version};
            try {
                listener(data);
            } catch (...) {
                // The listener is application code and sees keys and attributes: its exception text is not logged.
                logger.Error("Impression listener raised an exception; it still receives the next impressions.");
            }
        }
    }

    void Run() {
        while (true) {
            std::optional<Control> control_message;
            std::optional<Impressions> impression_message;
            {
                std::unique_lock<std::mutex> lock(mutex);
                signal.wait(lock, [&] { return !control.empty() || !impressions.empty() || stopped; });
                if (!control.empty()) {
                    control_message = std::move(control.front());
                    control.pop_front();
                } else if (!impressions.empty()) {
                    impression_message = std::move(impressions.front());
                    impressions.pop_front();
                    impression_count -= impression_message->impressions.size();
                } else {
                    break;
                }
            }
            if (control_message) Handle(*control_message);
            if (impression_message) Handle(*impression_message);
        }
        // Destroy clears the events state and drops the callbacks, which may hold SDK handles.
        {
            auto dropped_scopes = std::move(scopes);
            auto dropped_listener = std::move(listener);
            for (auto& entry : dropped_scopes) entry.second.manager.Destroy();
            scopes.clear();
            listener = nullptr;
        }
        {
            std::lock_guard<std::mutex> lock(mutex);
            done = true;
        }
        finished.notify_all();
    }
};

Dispatcher::Dispatcher(ImpressionListener listener, std::string instance_id, std::string sdk_version,
                       std::size_t capacity, runtime::Logger logger)
    : state_(std::make_shared<State>(capacity)) {
    state_->scopes.try_emplace("");
    state_->has_listener = static_cast<bool>(listener);
    state_->listener = std::move(listener);
    state_->instance_id = std::move(instance_id);
    state_->sdk_version = std::move(sdk_version);
    state_->logger = logger.WithComponent("events");
    auto state = state_;
    thread_ = runtime::StartThread([state] { state->Run(); });
    thread_id_ = thread_.get_id();
}

Dispatcher::~Dispatcher() { Stop(std::chrono::steady_clock::now()); }

runtime::EventSink Dispatcher::Sink() const {
    std::weak_ptr<State> weak = state_;
    return [weak](runtime::InternalEvent event, const runtime::NameSet& names) {
        auto state = weak.lock();
        if (!state) return;
        switch (event) {
            case runtime::InternalEvent::kFlagsUpdated:
                state->PushControl(Internal{core::SdkInternalEvent::kFlagsUpdated,
                                            EventMetadata{EventMetadata::Type::kFlagUpdate, names}, std::nullopt});
                break;
            case runtime::InternalEvent::kRuleBasedSegmentsUpdated:
                state->PushControl(Internal{core::SdkInternalEvent::kRuleBasedSegmentsUpdated,
                                            EventMetadata{EventMetadata::Type::kSegmentsUpdate, {}}, std::nullopt});
                break;
            case runtime::InternalEvent::kSegmentsUpdated:
                state->PushControl(Internal{core::SdkInternalEvent::kSegmentsUpdated,
                                            EventMetadata{EventMetadata::Type::kSegmentsUpdate, {}}, std::nullopt});
                break;
        }
    };
}

std::function<void(const std::string&, const runtime::NameSet&)> Dispatcher::KeySink() const {
    std::weak_ptr<State> weak = state_;
    return [weak](const std::string& key, const runtime::NameSet&) {
        if (auto state = weak.lock()) {
            // The SDK events spec: a membership change names no flags.
            state->PushControl(Internal{core::SdkInternalEvent::kSegmentsUpdated,
                                        EventMetadata{EventMetadata::Type::kSegmentsUpdate, {}}, key});
        }
    };
}

std::function<void()> Dispatcher::ReadyNotifier(std::function<EventMetadata()> metadata) const {
    std::weak_ptr<State> weak = state_;
    return [weak, metadata = std::move(metadata)] {
        if (auto state = weak.lock()) {
            state->PushControl(Internal{core::SdkInternalEvent::kSdkReady, metadata(), std::nullopt});
        }
    };
}

std::function<void()> Dispatcher::ReadyFromCacheNotifier(std::function<EventMetadata()> metadata) const {
    std::weak_ptr<State> weak = state_;
    return [weak, metadata = std::move(metadata)] {
        if (auto state = weak.lock()) {
            state->PushControl(Internal{core::SdkInternalEvent::kSdkReadyFromCache, metadata(), std::nullopt});
        }
    };
}

void Dispatcher::Notify(core::SdkInternalEvent event) {
    state_->PushControl(Internal{event, std::nullopt, std::nullopt});
}

void Dispatcher::Notify(core::SdkInternalEvent event, const std::string& scope) {
    state_->PushControl(Internal{event, std::nullopt, scope});
}

void Dispatcher::Notify(core::SdkInternalEvent event, const std::string& scope, EventMetadata metadata) {
    state_->PushControl(Internal{event, std::move(metadata), scope});
}

void Dispatcher::AddScope(const std::string& scope) { state_->PushControl(OpenScope{scope}); }

void Dispatcher::RemoveScope(const std::string& scope) { state_->PushControl(CloseScope{scope}); }

void Dispatcher::RegisterHandler(SdkEvent event, EventHandler handler) {
    RegisterHandler("", event, std::move(handler));
}

void Dispatcher::RegisterHandler(const std::string& scope, SdkEvent event, EventHandler handler) {
    if (!handler) {
        state_->logger.Warning(std::string("on: the ") + EventName(event) + " event handler is empty; ignoring it");
        return;
    }
    state_->PushControl(Register{scope, event, std::move(handler)});
}

void Dispatcher::impressions(std::vector<core::Impression> impressions, const Attributes* attributes) {
    if (impressions.empty() || !state_->has_listener) return;
    State& s = *state_;
    std::unique_lock<std::mutex> lock(s.mutex);
    if (s.stopped) return;
    const std::size_t room = s.capacity > s.impression_count ? s.capacity - s.impression_count : 0;
    std::size_t dropped = 0;
    if (impressions.size() > room) {
        dropped = impressions.size() - room;
        impressions.resize(room);
    }
    if (!impressions.empty()) {
        s.impression_count += impressions.size();
        std::optional<Attributes> attrs;
        if (attributes) attrs = *attributes;
        s.impressions.push_back(Impressions{std::move(impressions), std::move(attrs)});
        s.signal.notify_one();
    }
    const bool has_room = s.impression_count < s.capacity;
    if (dropped == 0 && !s.episode_active) return;
    s.drops += dropped;
    if (dropped > 0 && !s.episode_active) {
        s.episode_active = true;
        s.episode_dropped = dropped;
        lock.unlock();
        s.logger.Warning("the impression listener queue is full; " + std::to_string(dropped) +
                         " impressions were dropped. It holds at most `impressionsQueueSize` impressions");
        return;
    }
    s.episode_dropped += dropped;
    if (s.episode_active && has_room) {
        const auto total = s.episode_dropped;
        s.episode_dropped = 0;
        s.episode_active = false;
        lock.unlock();
        s.logger.Warning("the impression listener queue has room again; " + std::to_string(total) +
                         " impressions were dropped while it was full");
    }
}

void Dispatcher::Stop(std::chrono::steady_clock::time_point deadline) {
    {
        std::lock_guard<std::mutex> lock(state_->mutex);
        state_->stopped = true;
        state_->signal.notify_one();
    }
    if (!thread_.joinable()) return;
    if (std::this_thread::get_id() == thread_id_) {
        thread_.detach();
        return;
    }
    const auto limit = std::max(deadline, std::chrono::steady_clock::now() + kDispatcherGrace);
    std::unique_lock<std::mutex> lock(state_->mutex);
    if (state_->finished.wait_until(lock, limit, [&] { return state_->done; })) {
        lock.unlock();
        thread_.join();
        return;
    }
    // The thread keeps the state alive, so detaching is safe; the stuck callback is abandoned.
    const std::size_t queued = state_->impression_count;
    state_->impressions.clear();
    state_->impression_count = 0;
    state_->abandoned = true;
    lock.unlock();
    thread_.detach();
    state_->logger.Warning("the impression listener did not return in time; the events thread is abandoned and " +
                           std::to_string(queued) + " queued impressions are dropped");
}

std::uint64_t Dispatcher::ListenerDrops() const {
    std::lock_guard<std::mutex> lock(state_->mutex);
    return state_->drops;
}

bool Dispatcher::abandoned() const {
    std::lock_guard<std::mutex> lock(state_->mutex);
    return state_->abandoned;
}

}  // namespace split::detail
