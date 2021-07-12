#ifndef SPLITIO_COMPONENTS_TASK_SPLITS_HPP
#define SPLITIO_COMPONENTS_TASK_SPLITS_HPP

#include <condition_variable>
#include <memory>
#include <chrono>
#include <mutex>

#include <splitio/foundation/mpspp/loop.hpp>
#include <splitio/foundation/logging/logging.hpp>
#include <splitio/components/synchronizer/splits.hpp>
#include <splitio/components/runtime/runtime.hpp>


namespace splitio {
namespace components {
namespace synchronizer {
namespace tasks {

namespace detail {

class Awaiter
{
    public:

    explicit Awaiter(bool initial_state)
        : ready_{initial_state}
    {}

    Awaiter() = delete;
    ~Awaiter() = default;

    void set()
    {
        {
            std::lock_guard<std::mutex> lk{mtx_};
            ready_ = true;
        }
        var_.notify_all();
    }

    void wait()
    {
        std::unique_lock<std::mutex> lock{mtx_};
        if (!ready_) {
            var_.wait(lock, [this] { return ready_; });
        }
    }

    bool is_ready()
    {
        std::lock_guard<std::mutex> lk{mtx_};
        return ready_;
    }

    void reset()
    {
        std::lock_guard<std::mutex> lk{mtx_};
        ready_ = false;
    }

    private:
    bool ready_;
    std::mutex mtx_;
    std::condition_variable var_;
};

template<class EventLoop = foundation::mpspp::EventLoop>
class StopTimerTask
{
    public:
    using task_handle_t = typename EventLoop::TimerEventHandle;

    explicit StopTimerTask(task_handle_t&& handle) :
        handle_{std::move(handle)}
    {}

    StopTimerTask() = delete;
    ~StopTimerTask() = default;
    StopTimerTask(const StopTimerTask&) = delete;
    StopTimerTask(StopTimerTask&&) noexcept = default;
    StopTimerTask& operator=(const StopTimerTask&) = delete;
    StopTimerTask& operator=(StopTimerTask&&) noexcept = default;

    void operator()(EventLoop& l) { l.teardown_timer(std::move(handle_)); }

    private:
    task_handle_t handle_;
};

} // namespace detail

template<
    typename EventLoop = foundation::mpspp::EventLoop,
    typename SplitSync = SplitSynchronizer<>
>
class SplitRefreshPeriodicTask
{
    using task_handle_t = typename EventLoop::TimerEventHandle;
    using handler_t = typename EventLoop::TimerHandler;
    using submittable_t = typename EventLoop::Submittable;

    public:
    using loop_ptr_t = std::shared_ptr<EventLoop>;
    using split_sync_ptr_t = std::shared_ptr<SplitSync>;
    using logger_t = foundation::logging::Logger;
    using duration_t = std::chrono::steady_clock::duration;

    SplitRefreshPeriodicTask(logger_t logger, loop_ptr_t loop, split_sync_ptr_t split_sync, duration_t period) :
        logger_{std::move(logger)},
        loop_{std::move(loop)},
        sync_{std::move(split_sync)},
        period_{period},
        awaiter_{true}
    {}

    ~SplitRefreshPeriodicTask()
    {
        awaiter_.wait();
    }
    SplitRefreshPeriodicTask() = delete;
    SplitRefreshPeriodicTask(const SplitRefreshPeriodicTask&) = delete;
    SplitRefreshPeriodicTask(SplitRefreshPeriodicTask&&) noexcept = default;
    SplitRefreshPeriodicTask& operator=(const SplitRefreshPeriodicTask&) = delete;
    SplitRefreshPeriodicTask& operator=(SplitRefreshPeriodicTask&&) noexcept = default;

    void start()
    {
        std::lock_guard<std::mutex> lk{start_stop_mtx_};

        // NOTE: We could have just checked the handle, but it's set asyncrhonously by the event-loop thread.
        // This makes it possible for two subsequent calls to .start() to succeed and hence introduce
        // 2 split fetching tasks (or more) into the scheduler. That's why we use an instance bool,
        // that is set locally and within the context of a lock.
        if (active_) {
            SPLITIO_LOG_WARN(logger_, "split fetch task is already running, ignoring start call");
            return;
        }

        // Once the task is started we must make the awaiter non-ready
        awaiter_.reset();
        loop_->submit(submittable_t{[this](EventLoop& loop) {
            handle_ = loop.setup_timer(period_, [this]() { sync_->run(); }, true);
        }});
        active_ = true;
    }

    void stop()
    {
        std::lock_guard<std::mutex> lk{start_stop_mtx_};
        if (!active_) {
            SPLITIO_LOG_WARN(logger_, "split fetch task is not running, ignoring stop call");
            return;
        }
        loop_->submit(submittable_t{[this](EventLoop& loop) {
            loop.teardown_timer(std::move(handle_));
            awaiter_.set();
        }});
        active_ = false;
    }

    bool active_{};
    std::mutex start_stop_mtx_;
    logger_t logger_;
    loop_ptr_t loop_;
    split_sync_ptr_t sync_;
    duration_t period_;
    task_handle_t handle_;
    detail::Awaiter awaiter_;
};

} // namespace tasks
} // namespace synchronizer
} // namespace components
} // namespace splitio

#endif
