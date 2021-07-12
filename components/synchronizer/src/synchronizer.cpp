#include <chrono>

#include <splitio/foundation/backports/memory.hpp>
#include <splitio/foundation/backports/type_traits.hpp>
#include <splitio/components/synchronizer/synchronizer.hpp>

namespace splitio {
namespace components {
namespace synchronizer {

template<>
Synchronizer<>::pointer_t Synchronizer<>::build(const runtime::Runtime<>& runtime, split_storage_ptr split_storage,
        const config::TaskPeriods& periods)
{
    using foundation::backports::make_unique;
    auto split_sync{SplitSynchronizer<>::build(runtime, std::move(split_storage))};
    auto split_task{make_unique<tasks::SplitRefreshPeriodicTask<>>(runtime.logger(), runtime.loop(), std::move(split_sync), periods.split_refresh_rate)};
    return std::make_shared<Synchronizer<>>(runtime.logger(), std::move(split_sync), std::move(split_task)); 
}

} // namespace synchronizer
} // namespace components
} // namespace splitio
