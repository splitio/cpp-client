#include <splitio/foundation/mpspp/tetracker.hpp>

#include <chrono>

#include <splitio/foundation/backports/memory.hpp>


namespace splitio {
namespace foundation {
namespace mpspp {

void TimerEventTracker::update_pending(std::chrono::steady_clock::time_point now)
{
    while (has_incoming() && incoming_.peek()->at() <= now) {
        pending_.add(incoming_.pop());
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

const TimerEvent& TimerEventTracker::next_incoming() const
{
    return *(incoming_.cbegin()->get());
}

// For some reason appleclang complains that the handle received by the function above is only used in a
// "const-reference" mode, regardless of the std::move.
// NOLINTNEXTLINE(performance-unnecessary-value-param)
TimerEventTracker::HandlePointer TimerEventTracker::track(std::chrono::steady_clock::time_point when, bool repeatable, TimerEvent::Handler handler)
{
    return HandlePointer{backports::make_unique<EventHandle<TimerEvent>>(
            incoming_.emplace(std::make_shared<TimerEvent>(when, repeatable, std::move(handler)))
    )};
}

void TimerEventTracker::untrack(HandlePointer to_remove)
{
    to_remove->exec_if_valid([this](const TimerEventTracker::EventPointer& e) {
        incoming_.remove(e);
        pending_.remove(e);
    });
}

TimerEventTracker::EventPointer TimerEventTracker::pop_pending()
{
    return pending_.pop();
}

} // namespace mpspp
} // namespace foundation
} // namespace splitio
