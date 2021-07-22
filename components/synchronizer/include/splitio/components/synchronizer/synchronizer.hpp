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

/// \brief Struct used to configure the syncrhonizer periodic tasks
struct TaskPeriods
{
    using duration_t = std::chrono::steady_clock::duration;

    duration_t split_refresh_rate{std::chrono::seconds{5}};
};

} // namespace config

/// \brief  The Synchronizer class is used as a facade for all sort of sdk <-> split servers sync operations.
///
/// \tparam SplitSync       Component used to syncrhonize SplitChanges
/// \tparam SplkitSyncTask  Task that schedules periodic calls to the SplitSynchrhonizer
template<
    typename SplitSync = SplitSynchronizer<>, typename SplitSyncTask = tasks::SplitRefreshPeriodicTask<>
>
class Synchronizer
{

    public:
    using pointer_t = std::shared_ptr<Synchronizer>;
    using split_storage_ptr = std::shared_ptr<storage::SplitStorage>;
    using split_sync_ptr_t = typename SplitSync::pointer_t;
    using split_task_ptr_t = std::unique_ptr<SplitSyncTask>;
    using logger_t = foundation::logging::Logger;

    /// \brief  Constructor
    ///
    /// \param  logger      Logger shared pointer
    /// \param  split_sync  Split synchronizer shared pointer
    /// \param  split_task  Split synchronization task unique pointer
    Synchronizer(logger_t logger, split_sync_ptr_t split_sync, split_task_ptr_t split_task) :
        logger_{std::move(logger)},
        split_sync_{std::move(split_sync)},
        split_task_{std::move(split_task)}
    {}

    /// @name Defaulted/Deleted special member functions
    /// @{
    Synchronizer() = delete;
    ~Synchronizer() = default;
    Synchronizer(const Synchronizer&) = delete;
    Synchronizer(Synchronizer&&) noexcept = default;
    Synchronizer& operator=(const Synchronizer&) = delete;
    Synchronizer& operator=(Synchronizer&&) noexcept = delete;
    /// @}

    /// \brief  Factory method to build the syncrhonizer component with correct template arguments
    ///
    /// \param  runtime         Runtime container which holds the ev loop, http session, etc.
    /// \param  split_storage   Split storage
    /// \param  periods         Task periods
    ///
    /// \return    
    static pointer_t build(const runtime::Runtime<>& runtime, split_storage_ptr split_storage, const config::TaskPeriods& periods = {});

    /// \brief  Refresh splits in cache
    ///
    /// \tparam Callable    Type of the callable that should be executed when the op is done
    /// \param  target_cn   What change number to targfet
    /// \param  op          Function to invoke on completion (defaults to no-op)
    template<typename Callable = decltype(detail::no_op)>
    void refresh_splits(int64_t target_cn = -1, Callable op = detail::no_op)
    {
        split_sync_->run(target_cn, std::move(op));
    }

    /// \brief  Synchronize splits & segments
    ///
    /// \tparam Callable    Type of callable that should be invoked when the operation is done
    /// \param  op          Callable to invoke upon completion (defaults to no-op)
    template<typename Callable = decltype(detail::no_op)>
    void sync_all(Callable op = detail::no_op)
    {
        refresh_splits(-1, [this, op](bool success) {
            // TODO(mredolatti): This should call mysegments/segment_changes, and then invoke op with the final result
            (void)this;
            op(success);
        });
    }

    /// \brief  Start periodic fetch tasks
    void start_periodic_fetching()
    {
        split_task_->start();
    }

    /// \brief  Stop periodic fetch tasks
    void stop_periodic_fetching()
    {
        split_task_->stop();
    }

    private:
    logger_t logger_;
    split_sync_ptr_t split_sync_;
    split_task_ptr_t split_task_;
};

} // namespace synchronizer
} // namespace components
} // namespace splitio

#endif
