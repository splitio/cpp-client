#include <splitio/foundation/logging/logging.hpp>
#include <splitio/foundation/mpspp/loop.hpp>
#include <splitio/components/runtime/runtime.hpp>
#include <splitio/components/api/client.hpp>

namespace splitio {
namespace components {
namespace runtime {

template<> Runtime<> Runtime<>::build(std::string apikey, foundation::logging::Logger logger, api::SplitApiUrls&& urls)
{
    Runtime<>::loop_ptr_t loop{std::make_shared<foundation::mpspp::EventLoop>(logger)};
    Runtime<>::http_session_ptr_t session{foundation::mpspp_curl::Session::make(loop, logger)};
    Runtime<>::apiclient_ptr_t apiclient{std::make_shared<api::SplitApiClient<>>(api::DefaultHttpClient{session}, apikey, std::move(urls))};
    return Runtime<>{std::move(apikey), std::move(logger), std::move(loop), std::move(session), std::move(apiclient)};
}


} // namespace runtime
} // namespace components
} // namespace splitio
