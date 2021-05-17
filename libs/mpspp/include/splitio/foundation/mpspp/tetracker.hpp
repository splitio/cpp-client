#ifndef MPSPP_TE_TRACKER_HPP
#define MPSPP_TE_TRACKER_HPP

#include <chrono>
#include <memory>

#include <splitio/foundation/mpspp/event.hpp>
#include <splitio/foundation/mpspp/eventhandle.hpp>
#include <splitio/foundation/mpspp/heap.hpp>

#include <splitio/foundation/coreutil/expected.hpp>

namespace splitio {
namespace foundation {
namespace mpspp {

namespace detail {

// TODO(mredolatti): Move this template to some more general place
template<typename T>
class AscendingComparator
{
    public:
    bool operator()(const T& a, const T& b) const { return *b.get() < *a.get(); };
};

}; // namespace detail

class TimerEventTracker
{
    public:
    enum class Error
    {
        NoPendingEvents,
        NoIncomingEvents
    };

    using EventPointer = std::shared_ptr<TimerEvent>;
    using HandlePointer = std::unique_ptr<EventHandle<TimerEvent>>;
    using TimePoint = TimerEvent::TimePoint;
    using Duration = TimerEvent::Duration;
    using NextExpiration = coreutil::Expected<TimePoint, Error>;
    using NextExpirationErr = coreutil::Unexpected<TimerEventTracker::Error>;
    using NextPending = coreutil::Expected<EventPointer, Error>;
    using NextPendingErr = coreutil::Unexpected<Error>;

    TimerEventTracker() = default;
    ~TimerEventTracker() = default;
    TimerEventTracker(const TimerEventTracker&) = delete;
    TimerEventTracker(TimerEventTracker&&) = delete;
    TimerEventTracker& operator=(const TimerEventTracker&) = delete;
    TimerEventTracker& operator=(TimerEventTracker&&) = delete;

    void update_pending(std::chrono::steady_clock::time_point now);
    bool has_incoming() const;
    bool has_pending() const;
    NextExpiration next_expiration() const;
    HandlePointer track(TimePoint now, Duration after, bool repeatable, TimerEvent::Handler handler);
    void untrack(HandlePointer to_remove);
    NextPending pop_pending();

    private:
    using Comparator = detail::AscendingComparator<EventPointer>;
    util::IterablePriorityQueue<EventPointer, typename util::IterablePriorityQueue<EventPointer>::ContainerType, Comparator> incoming_;
    util::IterablePriorityQueue<EventPointer, typename util::IterablePriorityQueue<EventPointer>::ContainerType, Comparator> pending_;
};

} // namespace mpspp
} // namespace foundation
} // namespace splitio
#endif
