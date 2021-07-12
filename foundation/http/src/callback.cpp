#include <splitio/foundation/http/callback.hpp>
#include <splitio/foundation/http/sse.hpp>

namespace splitio {
namespace foundation {
namespace http {

RequestError::RequestError(Request::Id id, Error error) :
    id_{id},
    error_{error}
{}

Request::Id RequestError::id() const
{
    return id_;
}

Error RequestError::error() const
{
    return error_;
}

} // namespace http
} // namespace foundation
} // namespace splitio

namespace std {

std::ostream& operator<<(std::ostream& os, const splitio::foundation::http::Error& e)
{
    using splitio::foundation::http::Error;
    switch (e) {
        case Error::Ok:                                     os << "Ok"; break;
        case Error::Interrupted:                            os << "Interrupted"; break;
        case Error::RequestNotScheduled:                    os << "RequestNotScheduled"; break;
        case Error::UnsupportedProtocol:                    os << "UnsupportedProtocol"; break;
        case Error::MalformedUrl:                           os << "MalformedUrl"; break;
        case Error::ProxyResolutionFailed:                  os << "ProxyResolutionFailed"; break;
        case Error::HostResolutionFailed:                   os << "HostResolutionFailed"; break;
        case Error::ConnectionFailed:                       os << "ConnectionFailed"; break;
        case Error::UnknownServerReply:                     os << "UnknownServerReply"; break;
        case Error::AccessDenied:                           os << "AccessDenied"; break;
        case Error::Http2Error:                             os << "Http2Error"; break;
        case Error::ContentLengthMismatch:                  os << "ContentLengthMismatch"; break;
        case Error::UnsuccessfulStatus:                     os << "UnsuccessfulStatus"; break;
        case Error::OutOfMemory:                            os << "OutOfMemory"; break;
        case Error::Timeout:                                os << "Timeout"; break;
        case Error::RangeRequestNotSupported:               os << "RangeRequestNotSupported"; break;
        case Error::SslConnectError:                        os << "SslConnectError"; break;
        case Error::LdapBindFailure:                        os << "LdapBindFailure"; break;
        case Error::LdapSearchFailure:                      os << "LdapSearchFailure"; break;
        case Error::TooManyRedirects:                       os << "TooManyRedirects"; break;
        case Error::NoResponseFromServer:                   os << "NoResponseFromServer"; break;
        case Error::SslEngineError:                         os << "SslEngineError"; break;
        case Error::SendFailed:                             os << "SendFailed"; break;
        case Error::RecvFailed:                             os << "RecvFailed"; break;
        case Error::SslLocalCertificateError:               os << "SslLocalCertificateError"; break;
        case Error::SslCipherError:                         os << "SslCipherError"; break;
        case Error::SslServerCertificateValidationFailed:   os << "SslServerCertificateValidationFailed"; break;
        case Error::BadContentEncoding:                     os << "BadContentEncoding"; break;
        case Error::LdapInvalidUrl:                         os << "LdapInvalidUrl"; break;
        case Error::FileSizeExceeded:                       os << "FileSizeExceeded"; break;
        case Error::LoginFailed:                            os << "LoginFailed"; break;
        case Error::SslCertificateFileError:                os << "SslCertificateFileError"; break;
        case Error::SslEgineError:                          os << "SslEgineError"; break;
        case Error::BadCrlFile:                             os << "BadCrlFile"; break;
        case Error::SslIssuerError:                         os << "SslIssuerError"; break;
        case Error::NoConnectionAvailable:                  os << "NoConnectionAvailable"; break;
        case Error::SslPubkeyMismatch:                      os << "SslPubkeyMismatch"; break;
        case Error::SslInvalidCertificateStatus:            os << "SslInvalidCertificateStatus"; break;
        case Error::Http2StreamError:                       os << "Http2StreamError"; break;
        case Error::InternalError:                          os << "InternalError"; break;
    }
    return os;
}

std::ostream& operator<<(std::ostream& os, const splitio::foundation::http::sse::Error& e)
{
    using splitio::foundation::http::sse::Error;
    switch (e) {
        case Error::IncompleteChunk: os << "IncompleteChunk"; break;
        case Error::ParseError: os << "ParseError"; break;
    }
    return os;
}

std::ostream& operator<<(std::ostream& os, const splitio::foundation::http::sse::ConnectionEndReason& e)
{
    using splitio::foundation::http::sse::ConnectionEndReason;
    switch (e) {
        case ConnectionEndReason::ConnectionBroken: os << "ConnectionBroken"; break;
        case ConnectionEndReason::ServerClosedGracefully: os << "ServerSideClosedGracefully"; break;
        case ConnectionEndReason::UserRequestedShutdown: os << "UserRequestedShutdown"; break;
    }
    return os;
}

} // namespace std
