#ifndef MPSPP_DRIVERS_CURL_REQUEST_CONTEXT
#define MPSPP_DRIVERS_CURL_REQUEST_CONTEXT

#include <array>
#include <memory>
#include <string>
#include <sstream>

#include <splitio/foundation/http/request.hpp>
#include <splitio/foundation/http/callback.hpp>
#include <splitio/foundation/sse/callbacks.hpp>
#include <splitio/foundation/sse/parser.hpp>
#include <splitio/foundation/mpspp_curl/handles.hpp>
#include <splitio/foundation/mpspp_curl/headers.hpp>
#include <splitio/foundation/logging/logging.hpp>


namespace splitio {
namespace foundation {
namespace mpspp_curl {

class Session;

using FailCallbackArg = splitio::foundation::coreutil::Unexpected<http::Error>;


class BaseRequestContext
{
    public:
    using SessionPointer = std::shared_ptr<Session>;
    using SessionWeakPointer = std::weak_ptr<Session>;

    BaseRequestContext(http::Request::Id id, logging::Logger logger, http::Request request, const SessionPointer& session);
    BaseRequestContext() = delete;
    virtual ~BaseRequestContext() = default;
    BaseRequestContext(const BaseRequestContext&) = delete;
    BaseRequestContext& operator=(const BaseRequestContext&) = delete;
    BaseRequestContext(BaseRequestContext&&) = default;
    BaseRequestContext& operator=(BaseRequestContext&&) = default;

    EasyHandle& handle();
    const char* error();
    http::Request::Id id() const;
    void set_status_line(std::string&& status_line);
    void add_header(std::string&& name, std::string&& value);
    logging::Logger& logger();

    virtual void invoke_callback_success() = 0;
    virtual void invoke_callback_failure(http::Error err) = 0;
    virtual void handle_incoming_data(const std::string& data) = 0;

    protected:
    http::Request::Id id_;    
    EasyHandle handle_;
    http::Request request_;
    HeaderList headers_;
    http::Headers response_headers_;
    std::string status_line_;
    SessionWeakPointer session_;
    logging::Logger logger_;
    
    std::array<char, CURL_ERROR_SIZE> error_{'\0', '\0'};
};

class RegularRequestContext : public BaseRequestContext
{
    public:
    RegularRequestContext(http::Request::Id id, logging::Logger logger, http::Request request, const SessionPointer& general, http::Callback callback);
    void invoke_callback_success() override;
    void invoke_callback_failure(http::Error err) override;
    void handle_incoming_data(const std::string& data) override;
    ~RegularRequestContext() override = default;

    private:
    http::Callback callback_;
    std::stringstream response_body_builder_;
};

class StreamingRequestContext : public BaseRequestContext
{
    public:
    StreamingRequestContext(http::Request::Id id, logging::Logger logger, http::Request request, 
            const SessionPointer& general, sse::OnEventCallback on_event, sse::OnConnectionCloseCallback on_close);
    void invoke_callback_success() override;
    void invoke_callback_failure(http::Error) override;
    void handle_incoming_data(const std::string& data) override;
    ~StreamingRequestContext() override = default;

    private:
    sse::Parser parser_;
    sse::OnEventCallback on_event_;
    sse::OnConnectionCloseCallback on_close_;
};

} // namespace mpspp_curl
} // namespace foundation
} // namespace splitio

#endif
