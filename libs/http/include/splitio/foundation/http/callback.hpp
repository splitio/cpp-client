#ifndef MPSPP_HTTP_COMMONS_CALLBACK
#define MPSPP_HTTP_COMMONS_CALLBACK

#include <functional>
#include <splitio/foundation/http/response.hpp>
#include <splitio/foundation/coreutil/expected.hpp>

namespace splitio {
namespace foundation {
namespace http {


enum class HttpError
{
    RequestNotScheduled,
    DnsResolveFail,
    UnreachableHost
};

using CallbackArg = coreutil::Expected<Response, HttpError>;
using Callback = std::function<void(CallbackArg)>;

} // namespace http
} // namespace foundation
} // namespace splitio

#endif
