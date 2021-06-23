#ifndef SPLITIO_COMPONENTS_TASK_SPLITS_HPP
#define SPLITIO_COMPONENTS_TASK_SPLITS_HPP

#include <memory>
#include <chrono>
#include <mutex>

#include <splitio/foundation/mpspp/loop.hpp>
#include <splitio/components/synchronizer/synchronizer.hpp>


namespace splitio {
namespace components {
namespace tasks {

template<
    typename EventLoop = foundation::mpspp::EventLoop,
    typename Synchronizer = synchronizer::Synchronizer<>
>
class SplitRefreshPeriodicTask
{
    using loop_ptr_t = std::shared_ptr<EventLoop>;
    using synchronizer_ptr_t = std::shared_ptr<Synchronizer>;
    using milliseconds = std::chrono::milliseconds;
    using task_handle_t = typename EventLoop::TimerEventHandle;
    using handler_t = typename EventLoop::TimerHandler;
    using submittable_t = typename EventLoop::Submittable;

    public:

    SplitRefreshPeriodicTask(loop_ptr_t loop, synchronizer_ptr_t synchronizer, milliseconds period) :
        loop_{std::move(loop)},
        sync_{std::move(synchronizer)},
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
            handle_ = loop.setup_timer(period_, [this]() { sync_->refresh_splits(); }, true);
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
    synchronizer_ptr_t sync_;
    milliseconds period_;
    task_handle_t handle_;
    bool active_{};
    std::mutex start_stop_mtx_;
};

} // namespace tasks
} // namespace components
} // namespace splitio

#endif
