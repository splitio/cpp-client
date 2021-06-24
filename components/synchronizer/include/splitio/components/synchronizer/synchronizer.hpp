#ifndef SPLITIO_COMPONENTS_SYNCHRONIZER_HPP
#define SPLITIO_COMPONENTS_SYNCHRONIZER_HPP

#include <chrono>
#include <memory>
#include <splitio/foundation/logging/logging.hpp>
#include <splitio/components/storage/split.hpp>
#include <splitio/components/runtime/runtime.hpp>
#include <splitio/components/synchronizer/splits.hpp>
#include <splitio/components/synchronizer/split_task.hpp>

namespace splitio {
namespace components {
namespace synchronizer {

namespace config {
    struct TaskPeriods
    {
        std::chrono::milliseconds split_refresh_rate{5000};
    };
} // namespace config

template<
    typename SplitSync = SplitSynchronizer<>,
    typename SplitSyncTask = tasks::SplitRefreshPeriodicTask<>
>
class Synchronizer
{
    using Logger = foundation::logging::Logger;
    using split_sync_ptr_t = typename SplitSync::pointer_t;
    using split_task_ptr_t = std::unique_ptr<SplitSyncTask>;
    public:

    using pointer_t = std::shared_ptr<Synchronizer>;
    using split_storage_ptr = std::shared_ptr<storage::SplitStorage>;

    Synchronizer(Logger logger, split_sync_ptr_t split_sync, split_task_ptr_t&& split_task) :
        split_sync_{std::move(split_sync)},
        split_task_{std::move(split_task)},
        logger_{std::move(logger)}
    {}

    Synchronizer() = delete;
    ~Synchronizer() = default;
    Synchronizer(const Synchronizer&) = delete;
    Synchronizer(Synchronizer&&) noexcept = default;
    Synchronizer& operator=(const Synchronizer&) = delete;
    Synchronizer& operator=(Synchronizer&&) noexcept = delete;

    static pointer_t build(const runtime::Runtime<>& runtime, split_storage_ptr split_storage, const config::TaskPeriods& periods = {});

    template<typename Callable = decltype(detail::no_op)>
    void refresh_splits(int64_t target_cn = -1, Callable op = detail::no_op)
    {
        split_sync_->run(target_cn, std::move(op));
    }

    void start_periodic_fetching()
    {
        split_task_->start();
    }

    void stop_periodic_fetching()
    {
        split_task_->stop();
    }

    private:
    split_sync_ptr_t split_sync_;
    split_task_ptr_t split_task_;
    Logger logger_;

};

} // namespace synchronizer
} // namespace components
} // namespace splitio

#endif
