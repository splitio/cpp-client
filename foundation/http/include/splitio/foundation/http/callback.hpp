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

using CallbackArg = coreutil::Expected<Response, Error>;
using Callback = std::function<void(CallbackArg)>;

namespace sse {

enum class Error
{
    ParseError,
    IncompleteChunk
};

using OnEventCallbackArg = coreutil::Expected<Event, Error>;
using OnEventCallback = std::function<void(OnEventCallbackArg)>;

enum class ConnectionEndReason
{
    UserRequestedShutdown,
    ServerClosedGracefully,
    ConnectionBroken
};

using OnConnectionCloseCallback = std::function<void(ConnectionEndReason)>;

} // namespace sse


} // namespace http
} // namespace foundation
} // namespace splitio

namespace std {

std::ostream& operator<<(std::ostream& os, const splitio::foundation::http::Error& e);

} // namespace std

#endif
