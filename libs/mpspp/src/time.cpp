#include <splitio/foundation/mpspp/time.hpp>

namespace splitio {
namespace foundation {
namespace mpspp {
namespace detail {

TimeTracker::TimeTracker() :

    system_clock_now_{std::chrono::system_clock::now()},
    steady_clock_now_{std::chrono::steady_clock::now()},
    last_system_now_refresh_{steady_clock_now_},
    system_steady_diff_{system_clock_now_.time_since_epoch() - steady_clock_now_.time_since_epoch()}
{}

std::chrono::system_clock::time_point TimeTracker::realtime_now()
{
    return system_clock_now_;
}

std::chrono::steady_clock::time_point TimeTracker::steady_now()
{
    return steady_clock_now_;
}


void TimeTracker::refresh()
{
    auto odiff = system_steady_diff_;
    steady_clock_now_ = std::chrono::steady_clock::now();

//    TODO(mredolatti): Fix and enable this optimization
//    only fetch the realtime clock every 0.5*MIN_TIMEJUMP seconds
//    interpolate in the meantime
//    if (steady_clock_now_ - last_system_now_refresh_ < (detail::MinJumpTime * .5)) {
//        system_clock_now_ = system_steady_diff_ + steady_clock_now_;
//        return;
//    }

    last_system_now_refresh_ = steady_clock_now_;
    system_clock_now_ = std::chrono::system_clock::now();

    // loop a few times, before making important decisions.
    // on the choice of "4": one iteration isn't enough,
    // in case we get preempted during the calls to
    // ev_time and get_clock. a second call is almost guaranteed
    // to succeed in that case, though. and looping a few more times
    // doesn't hurt either as we only do this on time-jumps or
    // in the unlikely event of having been preempted here.
    for (std::size_t i = 4; --i; ) {
        system_steady_diff_ = system_clock_now_.time_since_epoch() - steady_clock_now_.time_since_epoch();
        auto diff = odiff - system_steady_diff_;
        if (((diff < std::chrono::seconds{0} ? -diff : diff) < MinJumpTime)) {
            return; /* all is well */
        }

        system_clock_now_ = std::chrono::system_clock::now();
        steady_clock_now_ = std::chrono::steady_clock::now();
        last_system_now_refresh_ = steady_clock_now_;
    }

    // TODO(mredolatti): Fix this to enable periodic tasks
    // timers depend on steady clock which doesn't jump, so no adjustment needed for them
    // periodics_reschedule();
}

} // namespace detail
} // namespace mpspp
} // namespace foundation
} // namespace splitio
