

#include <splitio/foundation/mpspp_curl/reqctx.hpp>
#include <splitio/foundation/mpspp_curl/session.hpp>

#include <splitio/foundation/backports/string_view.hpp>
#include <splitio/foundation/coreutil/expected.hpp>
#include <splitio/foundation/http/callback.hpp>
#include <splitio/foundation/http/response.hpp>
#include <splitio/foundation/http/sse.hpp>

#include <utility>

#ifdef _WIN32
    #define NOMINMAX
#endif

#include <curl/curl.h>

#ifdef _WIN32
    #undef NOMINMAX
#endif

namespace splitio {
namespace foundation {
namespace mpspp_curl {

using splitio::foundation::http::Response;


extern "C" {
    static size_t write_cb(char *ptr, size_t size, size_t nmemb, void *data);
    static int trace_cb(CURL *handle, curl_infotype type, char *data, size_t size, void *userptr);
    static size_t header_callback(const char *buffer, size_t size, size_t nitems, void *userdata);
}

// -- BaseRequestContext

BaseRequestContext::BaseRequestContext(http::Request::Id  id, logging::Logger logger, http::Request request, const SessionPointer& session) :
    id_{id},
    request_{std::move(request)},
    headers_{request_.headers()},
    session_{session},
    logger_{std::move(logger)}
{
    handle_.setopt(CURLOPT_URL, request_.url().c_str());
    handle_.setopt(CURLOPT_WRITEFUNCTION, write_cb);
    handle_.setopt(CURLOPT_WRITEDATA, this);
    handle_.setopt(CURLOPT_VERBOSE, 1L);
    handle_.setopt(CURLOPT_ERRORBUFFER, error_.data());
    handle_.setopt(CURLOPT_PRIVATE, this);
    handle_.setopt(CURLOPT_DEBUGFUNCTION, trace_cb);
    handle_.setopt(CURLOPT_DEBUGDATA, this);
    handle_.setopt(CURLOPT_LOW_SPEED_LIMIT, 1);
    handle_.setopt(CURLOPT_LOW_SPEED_TIME, request.read_timeout().count());
    handle_.setopt(CURLOPT_HTTPHEADER, headers_.raw());
    handle_.setopt(CURLOPT_HEADERFUNCTION, header_callback);
    handle_.setopt(CURLOPT_HEADERDATA, this);

    auto verb{request.verb()};
    switch (verb) {
        case http::Request::Verb::Patch:
        case http::Request::Verb::Put:
            handle_.setopt(CURLOPT_CUSTOMREQUEST, verb == (http::Request::Verb::Put) ? "PUT" : "PATCH");
        case http::Request::Verb::Post:
            handle_.setopt(CURLOPT_POSTFIELDS, request_.body().c_str());
            handle_.setopt(CURLOPT_POSTFIELDSIZE, request_.body().size());
            break;
        case http::Request::Verb::Delete:
            handle_.setopt(CURLOPT_CUSTOMREQUEST, "DELETE");
            break;
        case http::Request::Verb::Get:
            break;
    }
}

EasyHandle& BaseRequestContext::handle()
{
    return handle_;
}

const char* BaseRequestContext::error()
{
    return error_.data();
}

http::Request::Id BaseRequestContext::id() const
{
    return id_;
}

void BaseRequestContext::add_response_header(std::string&& name, std::string&& value)
{
    response_headers_.set(std::move(name), std::move(value));
}

void BaseRequestContext::set_status_line(std::string&& status_line)
{
    status_line_ = std::move(status_line);
}


logging::Logger& BaseRequestContext::logger()
{
    return logger_;
}

// -- RegularRequestContext

RegularRequestContext::RegularRequestContext(http::Request::Id id,
        logging::Logger logger,
        http::Request request,
        const SessionPointer& session,
        http::Callback callback) :
    BaseRequestContext{id, std::move(logger), std::move(request), session},
    callback_{std::move(callback)}
{}

void RegularRequestContext::invoke_callback_success()
{
    auto maybe_status_line{http::ResponseStatusLine::from_string(status_line_)};
    auto status_line{maybe_status_line.has_result() ? maybe_status_line.result() : http::ResponseStatusLine("", 0, "")};
    callback_(http::CallbackArg{Response{id_, std::move(status_line), response_body_builder_.str(), response_headers_}});

}

void RegularRequestContext::invoke_callback_failure(http::Error err)
{
    callback_(FailCallbackArg{http::RequestError{id_, err}});
}

void RegularRequestContext::handle_incoming_data(const std::string& data)
{
    response_body_builder_ << data;
}

// Streaming Request context
//
StreamingRequestContext::StreamingRequestContext(http::Request::Id id,
        logging::Logger logger,
        http::Request request,
        const SessionPointer& session,
        http::sse::OnEventCallback on_event,
        http::sse::OnConnectionCloseCallback on_close) :
    BaseRequestContext{id, logger, std::move(request), session},
    parser_{std::move(logger)},
    on_event_{std::move(on_event)},
    on_close_{std::move(on_close)}
{}

void StreamingRequestContext::invoke_callback_success()
{
    on_close_(http::sse::ConnectionEndReason::ServerClosedGracefully);
}

void StreamingRequestContext::invoke_callback_failure(http::Error err)
{
    if (err == http::Error::Interrupted) {
        SPLITIO_LOG_DEBUG(logger_, "StreamingRequestContext: User cancelled request with id {}", id_);
        on_close_(http::sse::ConnectionEndReason::UserRequestedShutdown);
        return;
    }
    SPLITIO_LOG_ERROR(logger_, "StreamingRequestContext: Request with id {}, terminated with error: {}", id_, err);
    on_close_(http::sse::ConnectionEndReason::ConnectionBroken);
}

void StreamingRequestContext::handle_incoming_data(const std::string& data)
{
    auto result{parser_.push_data(data)}; 
    if (!result.has_result()) {
        SPLITIO_LOG_WARN(logger_, "StreamingRequestContext: received chunk but no events were parsed. Satus: {}", result.error());
        switch (result.error()) {
            case http::sse::Parser::Status::NotReady:
                // Not enough data. Nothing to do here (possible, but still suspicious)
                SPLITIO_LOG_DEBUG(logger_, "StreamingRequestContext: Data received so far is insufficient to be parsed into an SSE Event");
                break;
            case http::sse::Parser::Status::Error:
                SPLITIO_LOG_ERROR(logger_, "The SSE Parser has reached an inconsistent state and will be resetted. Event might have been lost");
                break;
        }
        return;
    }

    for (auto& event : result.result()) {
        on_event_(http::sse::OnEventCallbackArg{std::move(event)});
    }
}

extern "C" {
    static size_t write_cb(char *ptr, size_t size, size_t nmemb, void *data)
    {
        size_t realsize = size * nmemb;
        auto str_data = std::string{ptr, realsize};
        auto* context = reinterpret_cast<RegularRequestContext*>(data);
        if (context != nullptr) {
            // TODO(mredolatti): See if we can avoid one of the copies. Currently we are:
            // copying to build std_data
            // copying again to sink data in stringstream
            SPLITIO_LOG_DEBUG(context->logger(), "RegularRequestContext - ({}) - Incoming body data: {}", context->id(), str_data);
            context->handle_incoming_data(str_data);
        }
        return realsize;
    } 

    static int trace_cb(CURL*, curl_infotype , char* data, size_t, void* userptr)
    {
        auto *context{reinterpret_cast<BaseRequestContext*>(userptr)};
        SPLITIO_LOG_TRACE(context->logger(), "BaseRequestContext - ({}) - CURL Verbose: {}", context->id(), data);
        return 0;
    }

    static size_t header_callback(const char *buffer, size_t size, size_t nitems, void *userdata)
    {
        auto total_size{size*nitems};
        if (total_size == 2 && buffer[0] == '\r' && buffer[1] == '\n') {
            return total_size;
        }

        auto* context{reinterpret_cast<BaseRequestContext*>(userdata)};
        auto line{backports::string_view(buffer, total_size)};
        const auto separator_idx{line.find(':')};
        if (separator_idx == -1) {
            SPLITIO_LOG_DEBUG(context->logger(), "BaseRequestContext - ({}) - Status line: ", context->id(), line.c_str());
            context->set_status_line(std::string{line});
            return total_size;
        }

        // We have a header:
        auto name{std::string(buffer, separator_idx)};
        auto value{std::string(buffer + separator_idx + 2 , line.size() - separator_idx - 4)}; // skipping ": " and "\r\n"
        SPLITIO_LOG_DEBUG(context->logger(), "BaseRequestContext - ({}) - Adding header [{}: {}]", context->id(), name, value);
        context->add_response_header(std::move(name), std::move(value));
        return total_size;
    }
}

} // namespace mpspp_curl
} // namespace foundation
} // namespace splitio
