#ifndef SPLITIO_FOUNDATION_SSE_CALLBACKS_HPP
#define SPLITIO_FOUNDATION_SSE_CALLBACKS_HPP

#include <splitio/foundation/sse/sse.hpp>
#include <splitio/foundation/coreutil/expected.hpp>
#include <ostream>

#include <functional>

namespace splitio {
namespace foundation {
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
} // namespace foundation
} // namespace splitio

namespace std {

std::ostream& operator<<(std::ostream& os, const splitio::foundation::sse::Error& e);
std::ostream& operator<<(std::ostream& os, const splitio::foundation::sse::ConnectionEndReason& e);

} // namespace std

#endif
