#ifndef MPSPP_DRIVERS_CURL_REQUEST_CONTEXT
#define MPSPP_DRIVERS_CURL_REQUEST_CONTEXT

#include <array>
#include <memory>
#include <string>
#include <sstream>

#include <splitio/foundation/http/request.hpp>
#include <splitio/foundation/http/callback.hpp>

#include <splitio/foundation/mpspp_curl/handles.hpp>
#include <splitio/foundation/mpspp_curl/headers.hpp>

namespace splitio {
namespace foundation {
namespace mpspp_curl {

class Session;

using splitio::foundation::http::Request;
using splitio::foundation::http::Headers;
using splitio::foundation::http::Callback;
using splitio::foundation::http::CallbackArg;
using splitio::foundation::http::HttpError;
using FailCallbackArg = splitio::foundation::coreutil::Unexpected<HttpError>;


class RequestContext
{
    public:
    using SessionPointer = std::shared_ptr<Session>;
    using SessionWeakPointer = std::weak_ptr<Session>;

    RequestContext(EasyHandle&& easy, Request request, const SessionPointer& general, Callback callback);
    RequestContext() = delete;
    ~RequestContext() = default;
    RequestContext(const RequestContext&) = delete;
    RequestContext& operator=(const RequestContext&) = delete;
    RequestContext(RequestContext&&) = default;
    RequestContext& operator=(RequestContext&&) = default;
    EasyHandle& handle();
    const char* error();
    void invoke_callback_success(int64_t status, std::string body);
    void invoke_callback_failure(HttpError err);
    std::stringstream& response_body_builder();

    private: 
    EasyHandle handle_;
    SessionWeakPointer general_;
    Request request_;
    Callback callback_;
    std::stringstream response_body_builder_;
    std::array<char, CURL_ERROR_SIZE> error_;
};

} // namespace mpspp_curl
} // namespace foundation
} // namespace splitio

#endif
