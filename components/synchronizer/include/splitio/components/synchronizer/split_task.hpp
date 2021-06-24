#ifndef SPLITIO_COMPONENTS_TASK_SPLITS_HPP
#define SPLITIO_COMPONENTS_TASK_SPLITS_HPP

#include <memory>
#include <chrono>
#include <mutex>

#include <splitio/foundation/mpspp/loop.hpp>
#include <splitio/components/synchronizer/splits.hpp>
#include <splitio/components/runtime/runtime.hpp>


namespace splitio {
namespace components {
namespace synchronizer {
namespace tasks {

template<
    typename EventLoop = foundation::mpspp::EventLoop,
    typename SplitSync = synchronizer::SplitSynchronizer<>
>
class SplitRefreshPeriodicTask
{
    using loop_ptr_t = std::shared_ptr<EventLoop>;
    using split_sync_ptr_t = std::shared_ptr<SplitSync>;
    using milliseconds = std::chrono::milliseconds;
    using task_handle_t = typename EventLoop::TimerEventHandle;
    using handler_t = typename EventLoop::TimerHandler;
    using submittable_t = typename EventLoop::Submittable;

    public:

    SplitRefreshPeriodicTask(loop_ptr_t loop, split_sync_ptr_t split_sync, milliseconds period) :
        loop_{std::move(loop)},
        sync_{std::move(split_sync)},
        period_{period}
    {}

    ~SplitRefreshPeriodicTask() = default;
    SplitRefreshPeriodicTask() = delete;
    SplitRefreshPeriodicTask(const SplitRefreshPeriodicTask&) = delete;
    SplitRefreshPeriodicTask(SplitRefreshPeriodicTask&&) noexcept = default;
    SplitRefreshPeriodicTask& operator=(const SplitRefreshPeriodicTask&) = delete;
    SplitRefreshPeriodicTask& operator=(SplitRefreshPeriodicTask&&) noexcept = default;

    void start()
    {
        std::lock_guard<std::mutex> lk{start_stop_mtx_};
        if (active_) {
            // TODO(mredolatti): Log!
            return;
        }
        loop_->submit(submittable_t{[this](EventLoop& loop) {
            handle_ = loop.setup_timer(period_, [this]() { sync_->run(); }, true);
        }});
        active_ = true;
    }

    void stop()
    {
        std::lock_guard<std::mutex> lk{start_stop_mtx_};
        if (!active_) {
            // TODO(mredolatti): Log!
            return;
        }
        loop_->submit(submittable_t{[this](EventLoop& loop) {
            loop.teardown_timer(std::move(handle_));
        }});
        active_ = false;
    }

    void schedule_now()
    {
        std::lock_guard<std::mutex> lk{start_stop_mtx_};
    }

    loop_ptr_t loop_;
    split_sync_ptr_t sync_;
    milliseconds period_;
    task_handle_t handle_;
    bool active_{};
    std::mutex start_stop_mtx_;
};

} // namespace tasks
} // namespace synchronizer
} // namespace components
} // namespace splitio

#endif
