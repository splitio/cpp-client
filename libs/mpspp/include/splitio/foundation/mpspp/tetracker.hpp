#ifndef MPSPP_TE_TRACKER_HPP
#define MPSPP_TE_TRACKER_HPP

#include <chrono>
#include <memory>

#include <splitio/foundation/mpspp/event.hpp>
#include <splitio/foundation/mpspp/eventhandle.hpp>
#include <splitio/foundation/mpspp/heap.hpp>

namespace splitio {
namespace foundation {
namespace mpspp {

class TimerEventTracker
{
    public:
    using EventPointer = std::shared_ptr<TimerEvent>;
    using HandlePointer = std::unique_ptr<EventHandle<TimerEvent>>;

    TimerEventTracker() = default;
    ~TimerEventTracker() = default;
    TimerEventTracker(const TimerEventTracker&) = delete;
    TimerEventTracker(TimerEventTracker&&) = delete;
    TimerEventTracker& operator=(const TimerEventTracker&) = delete;
    TimerEventTracker& operator=(TimerEventTracker&&) = delete;

    void update_pending(std::chrono::steady_clock::time_point now);
    bool has_incoming() const;
    bool has_pending() const;
    const TimerEvent& next_incoming() const;
    HandlePointer track(std::chrono::steady_clock::time_point when, bool repeatable, TimerEvent::Handler handler);
    void untrack(HandlePointer to_remove);
    EventPointer pop_pending();

    private:

    class PointerLess
    {
        public:
        bool operator()(const EventPointer& a, const EventPointer& b) const { return *a.get() < *b.get(); };
    };

    util::IterablePriorityQueue<EventPointer, typename util::IterablePriorityQueue<EventPointer>::ContainerType, PointerLess> incoming_;
    util::IterablePriorityQueue<EventPointer, typename util::IterablePriorityQueue<EventPointer>::ContainerType, PointerLess> pending_;
};

} // namespace mpspp
} // namespace foundation
} // namespace splitio
#endif
