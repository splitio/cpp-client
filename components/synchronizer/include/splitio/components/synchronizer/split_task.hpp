#ifndef SPLITIO_COMPONENTS_TASK_SPLITS_HPP
#define SPLITIO_COMPONENTS_TASK_SPLITS_HPP

#include <condition_variable>
#include <memory>
#include <chrono>
#include <mutex>

#include <splitio/foundation/coreutil/awaiter.hpp>
#include <splitio/foundation/mpspp/loop.hpp>
#include <splitio/foundation/logging/logging.hpp>
#include <splitio/components/synchronizer/splits.hpp>
#include <splitio/components/runtime/runtime.hpp>


namespace splitio {
namespace components {
namespace synchronizer {
namespace tasks {

/// \brief  Task classes provide an insterface to (un)schedule periodic syncrhonization of a specific function
///
/// \tparam EventLoop
/// \tparam SplitSync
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

    /// \brief  Constructor
    ///
    /// \param  logger      Logger instance wrapper
    /// \param  loop        Shared pointer to an event loop
    /// \param  split_sync  Shared pointer to a split syncrhonizer
    /// \param  period      How often to execute the task
    SplitRefreshPeriodicTask(logger_t logger, loop_ptr_t loop, split_sync_ptr_t split_sync, duration_t period) :
        logger_{std::move(logger)},
        loop_{std::move(loop)},
        sync_{std::move(split_sync)},
        period_{period},
        awaiter_{true}
    {}

    /// \brief  Non-default destructor.
    ///
    /// When a task instance is destroyed the task is forcefully stopped, and awaited for completion.
    ~SplitRefreshPeriodicTask()
    {
        stop();
        awaiter_.wait();
    }

    /// @name Defaulted/Deleted special member functions
    /// @{
    SplitRefreshPeriodicTask() = delete;
    SplitRefreshPeriodicTask(const SplitRefreshPeriodicTask&) = delete;
    SplitRefreshPeriodicTask(SplitRefreshPeriodicTask&&) noexcept = default;
    SplitRefreshPeriodicTask& operator=(const SplitRefreshPeriodicTask&) = delete;
    SplitRefreshPeriodicTask& operator=(SplitRefreshPeriodicTask&&) noexcept = default;
    /// @}

    /// \brief  Start scheduling the task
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

    /// \brief  Stop scheduling the task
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

    private:
    bool active_{};
    std::mutex start_stop_mtx_;
    logger_t logger_;
    loop_ptr_t loop_;
    split_sync_ptr_t sync_;
    duration_t period_;
    task_handle_t handle_;
    foundation::coreutil::Awaiter awaiter_;
};

} // namespace tasks
} // namespace synchronizer
} // namespace components
} // namespace splitio

#endif
