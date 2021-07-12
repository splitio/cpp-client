#ifndef MPSPP_DRIVERS_CURL_REQUEST_CONTEXT
#define MPSPP_DRIVERS_CURL_REQUEST_CONTEXT

#include <array>
#include <memory>
#include <string>
#include <sstream>

#include <splitio/foundation/http/request.hpp>
#include <splitio/foundation/http/callback.hpp>
#include <splitio/foundation/http/sse.hpp>
#include <splitio/foundation/mpspp_curl/handles.hpp>
#include <splitio/foundation/mpspp_curl/headers.hpp>
#include <splitio/foundation/logging/logging.hpp>


namespace splitio {
namespace foundation {
namespace mpspp_curl {

class Session;

using FailCallbackArg = splitio::foundation::coreutil::Unexpected<http::RequestError>;


/// \brief Abstract base class that groups requests/response execution contexts.
class BaseRequestContext
{
    public:
    using SessionPointer = std::shared_ptr<Session>;
    using SessionWeakPointer = std::weak_ptr<Session>;

    /// \brief Constructor
    ///
    /// \param id       Request id
    /// \param logger   Logger instance
    /// \param request  Request description
    /// \param session  Pointer to the actual http session where this request is being made
    BaseRequestContext(http::Request::Id id, logging::Logger logger, http::Request request, const SessionPointer& session);

    /// \name   Special functions
    /// \{
    BaseRequestContext() = delete;
    virtual ~BaseRequestContext() = default;
    BaseRequestContext(const BaseRequestContext&) = delete;
    BaseRequestContext& operator=(const BaseRequestContext&) = delete;
    BaseRequestContext(BaseRequestContext&&) = default;
    BaseRequestContext& operator=(BaseRequestContext&&) = default;
    /// \}

    /// \brief Access the easy handle associated to this request
    ///
    /// \return a reference to the internal handle
    EasyHandle& handle();

    /// \brief  Access to the error buffer
    ///
    /// \return const pointer to internal error buffer
    const char* error();

    /// \brief  Get the request Id
    ///
    /// \return Id of the current request
    http::Request::Id id() const;

    /// \brief  set the response status line
    ///
    /// \param status_line  raw string/status line
    void set_status_line(std::string&& status_line);

    /// \brief  Track a received response header
    ///
    /// \param name     Header name
    /// \param value    Header value
    void add_response_header(std::string&& name, std::string&& value);

    /// \brief  Access the logger
    ///
    /// \return reference to the logger
    logging::Logger& logger();

    /// \brief function to be called when a request/response is transferred successfuly
    ///
    /// This gets executed if we have a response, regardless of the status code
    virtual void invoke_callback_success() = 0;

    /// \brief  function to be called if there's an error
    ///
    /// \param err mapped transport error
    virtual void invoke_callback_failure(http::Error err) = 0;

    /// \brief  function to be called when response data is received
    ///
    /// \param  data    received data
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
    /// \brief Construct a context for a regular/stateless Http transfer
    ///
    /// \param id       Request id
    /// \param logger   Logger instance
    /// \param request  Request description
    /// \param session  Http session where this request is being executed
    /// \param callback Function to call when the transfer is finisehd (successfully or not)
    RegularRequestContext(http::Request::Id id, logging::Logger logger, http::Request request, const SessionPointer& session, http::Callback callback);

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
    /// \brief  Create a context for a streaming/long-lived transfer
    ///
    /// \param id       Request id
    /// \param logger   Logger instance
    /// \param request  Request description
    /// \param session  Http session where this request is being made  
    /// \param on_event Function to call when an SSE event is received
    /// \param on_close Function to call when the SSE connection is closed
    StreamingRequestContext(http::Request::Id id, logging::Logger logger, http::Request request, 
            const SessionPointer& session, http::sse::OnEventCallback on_event, http::sse::OnConnectionCloseCallback on_close);

    void invoke_callback_success() override;
    void invoke_callback_failure(http::Error) override;
    void handle_incoming_data(const std::string& data) override;
    ~StreamingRequestContext() override = default;

    private:
    http::sse::Parser parser_;
    http::sse::OnEventCallback on_event_;
    http::sse::OnConnectionCloseCallback on_close_;
};

} // namespace mpspp_curl
} // namespace foundation
} // namespace splitio

#endif
