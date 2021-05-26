#include <splitio/foundation/mpspp/clocks.hpp>

namespace splitio {
namespace foundation {
namespace mpspp {
namespace detail {

LoopClocks::LoopClocks(duration_t max_block_time, duration_t min_wait_time) :
    system_clock_now_{std::chrono::system_clock::now()},
    steady_clock_now_{std::chrono::steady_clock::now()},
    max_block_time_{max_block_time},
    min_wait_time_{min_wait_time},
    last_system_now_refresh_{steady_clock_now_},
    system_steady_diff_{system_clock_now_.time_since_epoch() - steady_clock_now_.time_since_epoch()}
{}

std::chrono::system_clock::time_point LoopClocks::realtime_now() const
{
    return system_clock_now_;
}

std::chrono::steady_clock::time_point LoopClocks::steady_now() const
{
    return steady_clock_now_;
}


void LoopClocks::refresh()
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
}

detail::GenericDuration LoopClocks::calculate_times(LoopClocks::time_point_t next_expiration) const
{
    detail::GenericDuration wait_time{max_block_time_};

    const auto next_expiration_in{next_expiration - steady_clock_now_};
    if (next_expiration_in < wait_time) {
        wait_time = next_expiration_in;
    }

    // now there are two more special cases left, either we have
    // already-expired timers, so we should not sleep, or we have timers
    // that expire very soon, in which case we need to wait for a minimum
    // amount of time for some event loop backends.
    if (wait_time < min_wait_time_) {
        wait_time = (wait_time <= std::chrono::steady_clock::duration::zero())
            ?  std::chrono::steady_clock::duration::zero() 
            : min_wait_time_;
    }

    return wait_time;
}

} // namespace detail
} // namespace mpspp
} // namespace foundation
} // namespace splitio
