#ifndef MPSPP_DRIVERS_CURL_SESSION
#define MPSPP_DRIVERS_CURL_SESSION

#include "splitio/foundation/sse/callbacks.hpp"
#include <memory>
#include <string>
#include <mutex>

#include <splitio/foundation/mpspp/loop.hpp>
#include <splitio/foundation/http/request.hpp>
#include <splitio/foundation/http/callback.hpp>
#include <splitio/foundation/http/response.hpp>
#include <splitio/foundation/mpspp_curl/reqctx.hpp>
#include <splitio/foundation/mpspp_curl/headers.hpp>
#include <splitio/foundation/logging/logging.hpp>


namespace splitio {
namespace foundation {
namespace mpspp_curl {

namespace detail {

class RequestIdGenerator
{
    public:
    RequestIdGenerator() = default;
    ~RequestIdGenerator() = default;
    RequestIdGenerator(const RequestIdGenerator&) = delete;
    RequestIdGenerator(RequestIdGenerator&&) = delete;
    RequestIdGenerator& operator=(const RequestIdGenerator&) = delete;
    RequestIdGenerator& operator=(RequestIdGenerator&&) = delete;

    http::Request::Id next();

    private:
    http::Request::Id next_{0};
    std::mutex mutex_;
};

} // namespace detail


class Session : public std::enable_shared_from_this<Session>
{
    public:
    using LoopPointer = std::shared_ptr<mpspp::EventLoop>;
    using Pointer = std::shared_ptr<Session>;

    static std::shared_ptr<Session> make(LoopPointer loop, logging::Logger);
    ~Session();

    http::Request::Id add_transfer(http::Request request, http::Callback callback);
    http::Request::Id add_streaming_transfer(http::Request request, sse::OnEventCallback on_event, sse::OnConnectionCloseCallback on_close);
    void cancel_transfer(http::Request::Id id);

    // Inner API (used from C callbacks)
    void track_socket(curl_socket_t socket, bool read, bool write);
    void reset_timer(std::chrono::milliseconds how_long);
    void stop_timer();
    void untrack_socket(curl_socket_t socket);
    logging::Logger& logger();

    private:
    using SocketMap = std::unordered_map<curl_socket_t, mpspp::EventLoop::FDEventHandle>;
    using ContextMap = std::unordered_map<http::Request::Id, std::unique_ptr<BaseRequestContext>>;

    Session(LoopPointer loop, logging::Logger logger);
    void handle_request_not_scheduled(ContextMap::iterator it, int64_t rc);
    void clear_finished_transfers();

    detail::RequestIdGenerator id_gen_;
    MultiHandle handle_;
    std::size_t max_ongoing_requests_;
    LoopPointer loop_;
    mpspp::EventLoop::TimerEventHandle timer_handle_;
    ContextMap connections_;
    SocketMap sockets_;
    logging::Logger logger_;
};


} // namespace mpspp_curl
} // namespace foundation
} // namespace splitio

#endif
