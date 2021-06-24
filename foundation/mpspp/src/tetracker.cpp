#include <splitio/foundation/mpspp/tetracker.hpp>

#include <chrono>

#include <splitio/foundation/backports/memory.hpp>


namespace splitio {
namespace foundation {
namespace mpspp {

void TimerEventTracker::update_pending(std::chrono::steady_clock::time_point now)
{
    while (has_incoming() && incoming_.peek()->at() <= now) {
        auto original{incoming_.pop()};
        if (!original->repeatable()) {
            pending_.add(std::move(original));
            continue;
        }

        // clone the event and add it to the pending queue.
        auto clone{std::make_shared<TimerEvent>(*original)};
        pending_.add(std::move(clone));

        // update the expiration time on the original event,
        // and re-add it to the priority queue
        original->regenerate();
        incoming_.add(std::move(original));
    }
}

bool TimerEventTracker::has_incoming() const
{
    return !incoming_.empty();
}

bool TimerEventTracker::has_pending() const
{
    return !pending_.empty();
}

TimerEventTracker::NextExpiration TimerEventTracker::next_expiration() const
{
    if (has_pending())  return TimerEventTracker::NextExpiration{std::chrono::seconds{0}};
    if (has_incoming()) return TimerEventTracker::NextExpiration{incoming_.cbegin()->get()->at()};
    /* else */          return TimerEventTracker::NextExpirationErr{TimerEventTracker::Error::NoIncomingEvents};
}

// For some reason appleclang complains that the handle received by the function above is only used in a
// "const-reference" mode, regardless of the std::move.
TimerEventTracker::HandlePointer TimerEventTracker::track(TimerEventTracker::TimePoint now,
        TimerEventTracker::Duration after,
        bool repeatable,
        TimerEvent::Handler handler)// NOLINT(performance-unnecessary-value-param)
{
    return HandlePointer{backports::make_unique<EventHandle<TimerEvent>>(
            incoming_.emplace(std::make_shared<TimerEvent>(now, after, repeatable, std::move(handler)))
    )};
}

void TimerEventTracker::untrack(HandlePointer to_remove)
{
    to_remove->exec_if_valid([this](const TimerEventTracker::EventPointer& e) {
        incoming_.remove(e);
        pending_.remove(e);
    });
}

TimerEventTracker::NextPending TimerEventTracker::pop_pending()
{
    return has_pending()
        ? NextPending{pending_.pop()}
        : NextPendingErr{TimerEventTracker::Error::NoPendingEvents};
}

} // namespace mpspp
} // namespace foundation
} // namespace splitio
