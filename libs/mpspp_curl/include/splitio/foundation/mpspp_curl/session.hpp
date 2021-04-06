#ifndef MPSPP_DRIVERS_CURL_SESSION
#define MPSPP_DRIVERS_CURL_SESSION

#include <memory>
#include <string>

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

using splitio::foundation::mpspp::EventLoop;
using splitio::foundation::http::Request;
using splitio::foundation::http::Callback;

class Session : public std::enable_shared_from_this<Session>
{
    public:
    using LoopPointer = std::shared_ptr<EventLoop>;

    static std::shared_ptr<Session> make(LoopPointer loop, logging::Logger);
    ~Session();

    void add_transfer(Request request, Callback callback);

    // Inner API
    void track_socket(curl_socket_t socket, CURL* easy_handle, bool on_read, bool on_write);
    void clear_finished_transfers();
    void reset_timer(std::chrono::milliseconds how_long);
    void stop_timer();
    void untrack_socket(curl_socket_t socket);
    logging::Logger& logger();

    private:
    using SocketMap = std::unordered_map<curl_socket_t, EventLoop::FDEventHandle>;
    using ConnectionMap = std::unordered_map<CURL*, RequestContext>;

    Session(LoopPointer loop, logging::Logger logger);

    logging::Logger logger_;
    MultiHandle handle_;
    std::size_t max_ongoing_requests_;

    LoopPointer loop_;
    EventLoop::TimerEventHandle timer_handle_;
    ConnectionMap connections_;
    SocketMap sockets_;
};

} // namespace mpspp_curl
} // namespace foundation
} // namespace splitio

#endif
