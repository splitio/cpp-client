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

/// \brief Class responsible for keeping track of timer events and their expirations/repeatedness
class TimerEventTracker
{
    public:
    /// \brief  Possible errors when trying to pop a timer from an empty queue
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

    /// \name Special functions
    /// \{
    TimerEventTracker() = default;
    ~TimerEventTracker() = default;
    TimerEventTracker(const TimerEventTracker&) = delete;
    TimerEventTracker(TimerEventTracker&&) = delete;
    TimerEventTracker& operator=(const TimerEventTracker&) = delete;
    TimerEventTracker& operator=(TimerEventTracker&&) = delete;
    /// \}

    /// \brief  Update pending tasks according to the new `now` value
    ///
    /// \param now  current time (from the monotonic clock)
    void update_pending(std::chrono::steady_clock::time_point now);

    /// \brief  Return whether we have incoming events
    ///
    /// \return true if there are events in the incoming queue
    bool has_incoming() const;

    /// \brief  Return whether there are pending events
    ///
    /// \return true if there are events in the pending queue
    bool has_pending() const;

    /// \brief 
    ///
    /// \return 
    NextExpiration next_expiration() const;

    /// \brief  Track a new timer event
    ///
    /// \param now          current time (as in monotonic clock)
    /// \param after        how long until event shuould be fired
    /// \param repeatable   whether the element is repeatable
    /// \param handler      What to do when the timer is fired
    ///
    /// \return             Pointer to an exclusive ownership handle
    HandlePointer track(TimePoint now, Duration after, bool repeatable, TimerEvent::Handler handler);

    /// \brief  Remove a timer from the tracker
    ///
    /// \param  to_remove handle of the timer being removed
    void untrack(HandlePointer to_remove);

    /// \brief  Pop a pending timer
    ///
    /// \return A pending timer if there's one, an error otherwise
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
