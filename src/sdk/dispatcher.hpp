#ifndef SPLIT_SDK_DISPATCHER_HPP_
#define SPLIT_SDK_DISPATCHER_HPP_

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "core/client.hpp"
#include "core/events.hpp"
#include "runtime/logger.hpp"
#include "runtime/sync.hpp"
#include "split/types.hpp"

namespace split::detail {

// SDK event handlers and the impression listener, ported from `events.rs`. Both run on one
// dedicated thread so a slow or throwing callback never blocks evaluation or synchronization.
//
// Two lanes: control messages (internal events, handler registrations) are never dropped and
// are served first; impressions are capped at `capacity` impressions and dropped beyond that.
// Stop is served last, so destroy still delivers the impressions already accepted.

// Minimum time `stop` gives the events thread, so a normal backlog still drains. A listener
// that never returns is abandoned after this.
inline constexpr std::chrono::milliseconds kDispatcherGrace{250};

class Dispatcher {
public:
    // Throws std::system_error when the thread cannot start.
    Dispatcher(ImpressionListener listener, std::string instance_id, std::string sdk_version, std::size_t capacity,
               runtime::Logger logger);
    ~Dispatcher();
    Dispatcher(const Dispatcher&) = delete;
    Dispatcher& operator=(const Dispatcher&) = delete;

    // Feeds synchronization updates into the events state machine. Safe to call after stop.
    runtime::EventSink Sink() const;
    // Same for readiness, which the runtime reports through its ready callback.
    std::function<void()> ReadyNotifier() const;
    // And for the moment persisted definitions were loaded.
    std::function<void()> ReadyFromCacheNotifier() const;

    void Notify(core::SdkInternalEvent event);
    void RegisterHandler(SdkEvent event, EventHandler handler);
    // Queues impressions for the listener. Nothing is queued without a listener; `attributes`
    // is copied only when something is queued.
    void impressions(std::vector<core::Impression> impressions, const Attributes* attributes);

    // Queues Stop behind what is already accepted, clears the events state, handlers and
    // listener, then waits until `deadline` (and at least kDispatcherGrace). Called from a
    // callback, it does not wait. Idempotent.
    void Stop(std::chrono::steady_clock::time_point deadline);

    // Impressions dropped because the listener lane was full.
    std::uint64_t ListenerDrops() const;
    // True once `stop` gave up waiting for a listener that did not return.
    bool abandoned() const;

    struct State;

private:
    std::shared_ptr<State> state_;
    std::thread thread_;
    std::thread::id thread_id_;
};

}  // namespace split::detail

#endif
