#include <splitio/components/runtime/runtime.hpp>
#include <splitio/components/synchronizer/splits.hpp>
#include <splitio/components/api/splits.hpp>

namespace splitio {
namespace components {
namespace synchronizer {

template<> SplitSynchronizer<>::pointer_t SplitSynchronizer<>::build(const runtime::Runtime<>& runtime, storage_ptr_t storage) //NOLINT
{
    return std::make_shared<SplitSynchronizer<>>(
            std::move(storage),
            api::SplitFetcher<>{runtime.api_client(), runtime.logger()},
            runtime.logger());
}

} // namespace synchronizer
} // namespace components
} // namespace splitio
