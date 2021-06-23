#include <splitio/components/synchronizer/synchronizer.hpp>

namespace splitio {
namespace components {
namespace synchronizer {

template<> Synchronizer<>::pointer_t
Synchronizer<>::build(api::DefaultHttpClient http_client, std::string apikey, Logger logger, api::SplitApiUrls urls, //NOLINT
        typename Synchronizer<>::split_storage_ptr split_storage) //NOLINT
{
    auto apiclient{std::make_shared<api::SplitApiClient<>>(std::move(http_client), std::move(apikey), std::move(urls))};
    return std::make_shared<Synchronizer<>>(std::move(apiclient), std::move(logger), std::move(split_storage));
    //return Synchronizer<>{std::move(apiclient), std::move(logger), std::move(split_storage)};
}


} // namespace synchronizer
} // namespace components
} // namespace splitio
