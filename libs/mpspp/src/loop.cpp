#include <splitio/foundation/mpspp/loop.hpp>

#include <exception>
#include <memory>
#include <utility>

namespace splitio {
namespace foundation {
namespace mpspp {

EventLoop::EventLoop(logging::Logger logger) :
    select_wrapper_{backend::SelectWrapper{logger}},
    fds_{logger},
    logger_{std::move(logger)},
    timeout_blocktime_{std::chrono::system_clock::duration::zero()},
    clocks_{detail::MaxBlockTime, detail::MinSelectWaitTime},
    io_blocktime_{std::chrono::system_clock::duration::zero()}
{
    setup_fd(sp_.read_handle(), true, false, [this](bool, bool) { sp_.ack(); }); // Async awakening
}

TimerEventTracker::HandlePointer EventLoop::setup_timer(std::chrono::steady_clock::duration delay, TimerEvent::Handler handler)
{
    active_event_count_++;
    return timers_.track(clocks_.steady_now(), delay, false, std::move(handler));
}

EventLoop::FDEventHandle EventLoop::setup_fd(platform::Handle handle, bool read, bool write, FDHandler handler)
{
    auto ref{fds_.track(handle, std::move(handler))};
    select_wrapper_.update(handle, read, write);
    active_event_count_++;
    return ref;
}

void EventLoop::teardown_fd(FDEventHandle&& handle) 
{
    handle->exec_if_valid([this](const FDTracker::EventPointer& e) { select_wrapper_.remove(e->fd()); });
    fds_.untrack(std::move(handle));
}

void EventLoop::teardown_timer(TimerEventHandle&& handle)
{
    timers_.untrack(std::move(handle));
}

void EventLoop::submit(EventLoop::Submittable task)
{
    incoming_.push(std::move(task));
    sp_.trigger();
}

void EventLoop::start()
{
    loop();
}

/*
std::pair<detail::GenericDuration, detail::GenericDuration> EventLoop::calculate_times() const
{
    std::chrono::steady_clock::duration wait_time{detail::GenericDuration::zero()};
    std::chrono::steady_clock::duration sleep_time{detail::GenericDuration::zero()};
    const auto previous_steady_now{clocks_.steady_now()}; // keep old time to calculate io_blocktime

    if (!flags_.single_iteration && active_event_count_) {
        wait_time = detail::MaxBlockTime;

        timers_.next_expiration().on_success([&wait_time, this](TimerEventTracker::TimePoint&& tp) {
            const auto to{tp - clocks_.steady_now()};
            if (wait_time > to) {
                wait_time = to;
            }
        });

        // don't let timeouts decrease the waittime below timeout_blocktime 
        if (wait_time < timeout_blocktime_) {
            wait_time = timeout_blocktime_;
        }

        // now there are two more special cases left, either we have
        // already-expired timers, so we should not sleep, or we have timers
        // that expire very soon, in which case we need to wait for a minimum
        // amount of time for some event loop backends.
        if (wait_time < detail::MinSelectWaitTime) {
            wait_time = (wait_time <= std::chrono::steady_clock::duration::zero())
                ?  std::chrono::steady_clock::duration::zero() 
                : detail::MinSelectWaitTime;
        }

        // extra check because io_blocktime is commonly 0
        if (io_blocktime_ > std::chrono::steady_clock::duration::zero()) {
            sleep_time = io_blocktime_ - (clocks_.steady_now() - previous_steady_now);

            if (sleep_time > wait_time - detail::MinSelectWaitTime)
                sleep_time = wait_time - detail::MinSelectWaitTime;

            if (sleep_time > std::chrono::steady_clock::duration::zero()) {
                std::this_thread::sleep_for(sleep_time);
                wait_time -= sleep_time;
            }
        }
    }
    return {wait_time, sleep_time};
}
*/

void EventLoop::invoke_pending_handlers()
{
    while (timers_.has_pending()) {
        auto ev{timers_.pop_pending()};
        ev.on_success([](const TimerEventTracker::EventPointer& ep) { ep->invoke_handler(); });
    }

    while (fds_.has_pending()) {
        const auto ev{fds_.pop_pending()};
        ev->invoke_handler();
    }
}

void EventLoop::invoke_async()
{
    while (incoming_.has_items()) {
        const auto callable{incoming_.pop_if_not_empty()};
        if (callable.has_result()) {
            callable.result()(*this);
        }
    }
}

void EventLoop::loop()
{
    loop_done_.store(false);
    do {
        if (loop_done_.load()) {
            break;
        }

        // update time to cancel out callback processing overhead
        clocks_.refresh();

        // calculate blocking time
        detail::GenericDuration wait_time;
        detail::GenericDuration sleep_time;
        std::tie(wait_time, sleep_time) = clocks_.calculate_times(timers_.has_pending()
                ? detail::Clocks::time_point_t{timers_.next_expiration().result()}
                : detail::Clocks::time_point_t::max());

        ++iteration_count_;

        // Wait for an event to happen
        select_wrapper_.poll(fds_, wait_time);
        if (loop_done_.load()) {
            // if stop was requested from an async task
            return;
        }

        // In case we were awaken by an async event, handle it immediately,
        // since it may schedule a new timer.
        invoke_async();         

        clocks_.refresh();

        timers_.update_pending(clocks_.steady_now());

        invoke_pending_handlers();
 
    } while (active_event_count_ > 0 && !loop_done_.load());
}

} // namespace mpspp
} // namespace foundation
} // namespace splitio
