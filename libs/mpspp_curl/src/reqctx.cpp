#include <splitio/foundation/mpspp_curl/reqctx.hpp>

#include <splitio/foundation/mpspp_curl/session.hpp>

#include <splitio/foundation/coreutil/expected.hpp>
#include <splitio/foundation/http/callback.hpp>
#include <splitio/foundation/http/response.hpp>

#include <curl/curl.h>

namespace splitio {
namespace foundation {
namespace mpspp_curl {

using splitio::foundation::http::Response;


extern "C" {
    static size_t write_cb(char *ptr, size_t size, size_t nmemb, void *data);
    int trace_cb(CURL *handle, curl_infotype type, char *data, size_t size, void *userptr);
}

RequestContext::RequestContext(EasyHandle&& easy, Request request, const SessionPointer& general, Callback callback) :
    handle_{std::move(easy)},
    general_{general},
    request_{std::move(request)},
    callback_{std::move(callback)}
{
    error_[0] = '\0';
    handle_.setopt(CURLOPT_URL, request_.url().c_str());
    handle_.setopt(CURLOPT_WRITEFUNCTION, write_cb);
    handle_.setopt(CURLOPT_WRITEDATA, this);
    handle_.setopt(CURLOPT_VERBOSE, 1L);
    handle_.setopt(CURLOPT_ERRORBUFFER, error_.data());
    handle_.setopt(CURLOPT_PRIVATE, this);
    handle_.setopt(CURLOPT_LOW_SPEED_TIME, 3L);
    handle_.setopt(CURLOPT_LOW_SPEED_LIMIT, 10L);
    handle_.setopt(CURLOPT_DEBUGFUNCTION, trace_cb);
    handle_.setopt(CURLOPT_DEBUGDATA, general.get());

    /* TODO!
    if (!request_.headers().empty()) {
       handle_.setopt(CURLOPT_HTTPHEADER, request_.headers().get());
    }
    */

    auto verb{request.verb()};
    switch (verb) {
        case Request::Verb::Patch:
        case Request::Verb::Put:
            handle_.setopt(CURLOPT_CUSTOMREQUEST, verb == (Request::Verb::Put) ? "PUT" : "PATCH");
        case Request::Verb::Post:
            handle_.setopt(CURLOPT_POSTFIELDS, request_.body().c_str());
            handle_.setopt(CURLOPT_POSTFIELDSIZE, request_.body().size());
            break;
        case Request::Verb::Delete:
            handle_.setopt(CURLOPT_CUSTOMREQUEST, "DELETE");
            break;
        case Request::Verb::Get:
            break;
    }
}

EasyHandle& RequestContext::handle()
{
    return handle_;
}

std::stringstream& RequestContext::response_body_builder()
{
    return response_body_builder_;
}

void RequestContext::invoke_callback_success(int64_t status, std::string body)
{
    callback_(CallbackArg{Response{static_cast<int>(status), std::move(body), Headers{}}});
}

void RequestContext::invoke_callback_failure(HttpError err)
{
    callback_(FailCallbackArg{err});
}

const char* RequestContext::error()
{
    return error_.data();
}

extern "C" {
    static size_t write_cb(char *ptr, size_t size, size_t nmemb, void *data)
    {
        size_t realsize = size * nmemb;
        auto str_data = std::string(ptr, realsize);
        auto* conn = reinterpret_cast<RequestContext*>(data);
        if (conn != nullptr) {
            conn->response_body_builder() << str_data;
        }
        return realsize;
    } 

    int trace_cb(CURL*, curl_infotype , char* data, size_t, void* userptr)
    {
        auto *session{reinterpret_cast<Session*>(userptr)};
        SPLITIO_LOG_TRACE(session->logger(), "Http Session - CURL Verbose: {}", data);
        return 0;
    }

}

} // namespace mpspp_curl
} // namespace foundation
} // namespace splitio
