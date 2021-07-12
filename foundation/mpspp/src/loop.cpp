#include <chrono>
#include <mutex>
#include <splitio/foundation/mpspp/loop.hpp>

#include <exception>
#include <memory>
#include <thread>
#include <utility>

namespace splitio {
namespace foundation {
namespace mpspp {

EventLoop::EventLoop(logging::Logger logger) :
    select_wrapper_{backend::SelectWrapper{logger}},
    clocks_{detail::MaxBlockTime, detail::MinSelectWaitTime},
    fds_{logger},
    logger_{std::move(logger)},
    shutdown_complete_{std::make_shared<std::atomic_bool>(false)}
{
    setup_fd(sp_.read_handle(), true, false, [this](bool, bool) { sp_.ack(); }); // Async awakening
}

EventLoop::~EventLoop()
{
    stop(true);
}


TimerEventTracker::HandlePointer EventLoop::setup_timer(std::chrono::steady_clock::duration delay,
        TimerEvent::Handler handler,
        bool repeatable)
{
    active_event_count_++;
    return timers_.track(clocks_.steady_now(), delay, repeatable, std::move(handler));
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

void EventLoop::on_shutdown(ShutdownHandler handler)
{
    on_shutdown_.push(std::move(handler));
}

void EventLoop::start()
{
    thread_id_ = std::this_thread::get_id();
    loop();
}

std::thread::id EventLoop::running_thread_id() const
{
    return thread_id_;
}


void EventLoop::stop(bool blocking)
{
    // keep a local ref of the flag in case the loop goes out of scope while waiting
    // fot itself to complete
    auto shutdown_complete{shutdown_complete_};

    std::unique_lock<std::mutex> l{shutdown_mutex_};
    if (loop_done_.load()) {
        return;
    }

    // set the flag and interrupt the loop to shut it down
    loop_done_.store(true);
    sp_.trigger();
    if (!blocking) {
        return;
    }

    shutdown_waiter_.wait(l, [&shutdown_complete]() { return shutdown_complete->load(); });
}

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

void EventLoop::invoke_shutdown_handlers()
{
    while (!on_shutdown_.empty()) {
        const auto callable{on_shutdown_.atomic_pop()};
        if (callable.has_result()) {
            callable.result()();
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
        auto wait_time{clocks_.calculate_times(timers_.next_expiration()
                .result_or(detail::LoopClocks::time_point_t::max()))};

        ++iteration_count_;

        // Wait for an event to happen
        select_wrapper_.poll(fds_, wait_time);
        if (loop_done_.load()) {
            // Call any pending async task in case cleanup was scheduled, and exit
            invoke_shutdown_handlers();
            break;
        }

        // In case we were awaken by an async event, handle it immediately,
        // since it may schedule a new timer.
        invoke_async();
        clocks_.refresh();

        timers_.update_pending(clocks_.steady_now());

        invoke_pending_handlers();
 
    } while (active_event_count_ > 0 && !loop_done_.load());

    {
        std::lock_guard<std::mutex> l{shutdown_mutex_};
        shutdown_complete_->store(true);
    }
    shutdown_waiter_.notify_all();
}

} // namespace mpspp
} // namespace foundation
} // namespace splitio
