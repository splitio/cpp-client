#include <splitio/components/runtime/runtime.hpp>
#include <splitio/components/synchronizer/splits.hpp>
#include <splitio/components/api/splits.hpp>

namespace splitio {
namespace components {
namespace synchronizer {

template<> SplitSynchronizer<>::pointer_t SplitSynchronizer<>::build(const runtime::Runtime<>& runtime, storage_ptr_t storage) //NOLINT
{
    api::SplitFetcher<> fetcher{runtime.api_client(), runtime.logger()};
    return std::make_shared<SplitSynchronizer<>>(std::move(storage), std::move(fetcher), runtime.logger());
}


} // namespace synchronizer
} // namespace components
} // namespace splitio
