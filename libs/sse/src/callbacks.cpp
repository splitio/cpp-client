#include <splitio/foundation/sse/callbacks.hpp>

namespace std {

std::ostream& operator<<(std::ostream& os, const splitio::foundation::sse::Error& e)
{
    using splitio::foundation::sse::Error;
    switch (e) {
        case Error::IncompleteChunk: os << "IncompleteChunk"; break;
        case Error::ParseError: os << "ParseError"; break;
    }
    return os;
}

std::ostream& operator<<(std::ostream& os, const splitio::foundation::sse::ConnectionEndReason& e)
{
    using splitio::foundation::sse::ConnectionEndReason;
    switch (e) {
        case ConnectionEndReason::ConnectionBroken: os << "ConnectionBroken"; break;
        case ConnectionEndReason::ServerClosedGracefully: os << "ServerSideClosedGracefully"; break;
        case ConnectionEndReason::UserRequestedShutdown: os << "UserRequestedShutdown"; break;
    }
    return os;
}

} // namespace std

