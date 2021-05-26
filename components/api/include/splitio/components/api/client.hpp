#include <splitio/foundation/http/client.hpp>
#include <splitio/foundation/mpspp_curl/session.hpp>

namespace splitio {
namespace components {
namespace api {

using splitio::foundation::mpspp_curl::Session;
using HttpClient = splitio::foundation::http::BasicHttpClient<Session::Pointer>;

} // namespace api
} // namespace components
} // namespace splitio
