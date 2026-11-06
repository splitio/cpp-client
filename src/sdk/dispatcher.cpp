#include "sdk/dispatcher.hpp"

#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <variant>

namespace split::detail {

namespace {

struct Internal {
    core::SdkInternalEvent event;
    std::optional<EventMetadata> metadata;
};
struct Register {
    SdkEvent event;
    EventHandler handler;
};
struct Impressions {
    std::vector<core::Impression> impressions;
    std::optional<Attributes> attributes;
};
using Control = std::variant<Internal, Register>;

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

    // Touched by the events thread only, except `has_listener`, which never changes.
    core::EventsManager manager;
    std::map<SdkEvent, EventHandler> handlers;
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

    void DeliverEvent(SdkEvent event, const std::optional<EventMetadata>& metadata) {
        auto it = handlers.find(event);
        if (it == handlers.end() || !it->second) return;
        const EventMetadata* meta = event == SdkEvent::kSdkUpdate && metadata ? &*metadata : nullptr;
        try {
            it->second(event, meta);
        } catch (...) {
            logger.Error(std::string("Error running the ") + EventName(event) + " event handler");
        }
    }

    void Handle(Control& message) {
        if (auto* internal = std::get_if<Internal>(&message)) {
            for (auto e : manager.NotifyInternalEvent(internal->event)) DeliverEvent(FromCore(e), internal->metadata);
            return;
        }
        auto& reg = std::get<Register>(message);
        if (handlers.count(reg.event)) return;
        handlers.emplace(reg.event, std::move(reg.handler));
        if (manager.RegisterHandler(ToCore(reg.event))) DeliverEvent(reg.event, std::nullopt);
    }

    void Handle(Impressions& message) {
        if (!listener) return;
        for (auto& impression : message.impressions) {
            ImpressionData data{ToPublic(std::move(impression)), message.attributes, instance_id, sdk_version};
            try {
                listener(data);
            } catch (...) {
                logger.Error("Impression listener raised an exception");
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
        manager.Destroy();
        {
            auto dropped_handlers = std::move(handlers);
            auto dropped_listener = std::move(listener);
            handlers.clear();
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
    state_->has_listener = static_cast<bool>(listener);
    state_->listener = std::move(listener);
    state_->instance_id = std::move(instance_id);
    state_->sdk_version = std::move(sdk_version);
    state_->logger = std::move(logger);
    auto state = state_;
    thread_ = std::thread([state] { state->Run(); });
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
                                            EventMetadata{EventMetadata::Type::kFlagUpdate, names}});
                break;
            case runtime::InternalEvent::kRuleBasedSegmentsUpdated:
                state->PushControl(Internal{core::SdkInternalEvent::kRuleBasedSegmentsUpdated,
                                            EventMetadata{EventMetadata::Type::kSegmentsUpdate, {}}});
                break;
            case runtime::InternalEvent::kSegmentsUpdated:
                state->PushControl(Internal{core::SdkInternalEvent::kSegmentsUpdated,
                                            EventMetadata{EventMetadata::Type::kSegmentsUpdate, names}});
                break;
        }
    };
}

std::function<void()> Dispatcher::ReadyNotifier() const {
    std::weak_ptr<State> weak = state_;
    return [weak] {
        if (auto state = weak.lock()) state->PushControl(Internal{core::SdkInternalEvent::kSdkReady, std::nullopt});
    };
}

std::function<void()> Dispatcher::ReadyFromCacheNotifier() const {
    std::weak_ptr<State> weak = state_;
    return [weak] {
        if (auto state = weak.lock()) {
            state->PushControl(Internal{core::SdkInternalEvent::kSdkReadyFromCache, std::nullopt});
        }
    };
}

void Dispatcher::Notify(core::SdkInternalEvent event) { state_->PushControl(Internal{event, std::nullopt}); }

void Dispatcher::RegisterHandler(SdkEvent event, EventHandler handler) {
    if (!handler) {
        state_->logger.Warning(std::string("on: the ") + EventName(event) + " event handler is empty; ignoring it");
        return;
    }
    state_->PushControl(Register{event, std::move(handler)});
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
