#include "splitio/foundation/http/callback.hpp"
#include <splitio/components/api/splits.hpp>
#include <string>

#include <splitio/foundation/http/request.hpp>
#include <splitio/foundation/http/response.hpp>

namespace splitio {
namespace components {
namespace api {

using splitio::foundation::http::Request;
using splitio::foundation::http::CallbackArg;

std::string SplitFetcher::fetch(int64_t change_number)
{
    (void)change_number;
    client_.schedule(Request::Builder{}.build(), [](const CallbackArg& c) {
        (void)c;
    });
    return "s";
}

} // namespace api
} // namespace components
} // namespace splitio
