#ifndef MPSPP_HTTP_COMMONS_CALLBACK
#define MPSPP_HTTP_COMMONS_CALLBACK

#include <functional>
#include <ostream>
#include <splitio/foundation/http/sse.hpp>
#include <splitio/foundation/http/response.hpp>
#include <splitio/foundation/coreutil/expected.hpp>

namespace splitio {
namespace foundation {
namespace http {


/// \brief Transport level errors
enum class Error : int64_t
{
    Ok,
    RequestNotScheduled,
    UnsupportedProtocol,
    MalformedUrl,
    ProxyResolutionFailed,
    HostResolutionFailed,
    ConnectionFailed,
    UnknownServerReply,
    AccessDenied,
    Http2Error,
    ContentLengthMismatch,
    UnsuccessfulStatus,
    OutOfMemory,
    Timeout,
    RangeRequestNotSupported,
    SslConnectError,
    LdapBindFailure,
    LdapSearchFailure,
    TooManyRedirects,
    NoResponseFromServer,
    SslEngineError,
    SendFailed,
    RecvFailed,
    SslLocalCertificateError,
    SslCipherError,
    SslServerCertificateValidationFailed,
    BadContentEncoding,
    LdapInvalidUrl,
    FileSizeExceeded,
    LoginFailed,
    SslCertificateFileError,
    SslEgineError,
    BadCrlFile,
    SslIssuerError,
    NoConnectionAvailable,
    SslPubkeyMismatch,
    SslInvalidCertificateStatus,
    Http2StreamError,
    Interrupted,
    InternalError
};

class RequestError
{
    public:
    RequestError(Request::Id id, Error error);
    ~RequestError() = default;
    RequestError(const RequestError&) = default;
    RequestError(RequestError&&) = default;
    RequestError& operator=(const RequestError&) = delete;
    RequestError& operator=(RequestError&&) = delete;

    Request::Id id() const;
    Error error() const;

    private:
    const Request::Id id_;
    const Error error_;
};

/// \brief Argument to provide to statless HTTP request callbacks (Response + error)
using CallbackArg = coreutil::Expected<Response, RequestError>;

/// \brief Tyoe of callback to invoke when a request finishes
using Callback = std::function<void(CallbackArg)>;

namespace sse {

/// \brief SSE specific error values
enum class Error
{
    ParseError,
    IncompleteChunk
};

/// \brief Argument to provide to sse callbacks whenever something happens (event or error)
using OnEventCallbackArg = coreutil::Expected<Event, Error>;

/// \brief Callback to execute whenever an event or error happens
using OnEventCallback = std::function<void(OnEventCallbackArg)>;

/// \brief SSE Connection end reason values
enum class ConnectionEndReason
{
    UserRequestedShutdown,
    ServerClosedGracefully,
    ConnectionBroken
};

/// \brief Callback to execute whenever the connection closes (includes the reason)
using OnConnectionCloseCallback = std::function<void(ConnectionEndReason)>;

} // namespace sse


} // namespace http
} // namespace foundation
} // namespace splitio

namespace std {

/// \brief  Write an http error to an ostream for "pretty-printing"
///
/// \param os   Output stream to write to
/// \param e    Error to write
///
/// \return     reference to the updated ostream
std::ostream& operator<<(std::ostream& os, const splitio::foundation::http::Error& e);

} // namespace std

#endif
