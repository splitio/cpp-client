#ifndef MPSPP_DRIVERS_CURL_SESSION
#define MPSPP_DRIVERS_CURL_SESSION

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

/// \brief  Class that generates request ids sequentially in a thread-safe manner
class RequestIdGenerator
{
    public:
    /// \name Special functions
    /// \{
    RequestIdGenerator() = default;
    ~RequestIdGenerator() = default;
    RequestIdGenerator(const RequestIdGenerator&) = delete;
    RequestIdGenerator(RequestIdGenerator&&) = delete;
    RequestIdGenerator& operator=(const RequestIdGenerator&) = delete;
    RequestIdGenerator& operator=(RequestIdGenerator&&) = delete;
    /// \}

    /// \brief  Generate a request id
    ///
    /// \return The next id
    http::Request::Id next();

    private:
    http::Request::Id next_{0};
    std::mutex mutex_;
};

} // namespace detail


/// \brief  Http session that can multiplex several requests in a single thread
class Session : public std::enable_shared_from_this<Session>
{
    public:
    using LoopPointer = std::shared_ptr<mpspp::EventLoop>;
    using Pointer = std::shared_ptr<Session>;

    /// \brief  Create a session in heap as a shared pointer
    ///
    /// \param loop     Shared pointer to an event loop, to schedule timers and register fd/socket events
    /// \param logger   Logger instance
    ///
    /// \return a shared pointer to a new session
    static std::shared_ptr<Session> make(const LoopPointer& loop, logging::Logger);

    /// \name Special functions
    /// \{
    ~Session();
    Session() = delete;
    Session(const Session&) = delete;
    Session(Session&&) noexcept = delete;
    Session& operator=(const Session&) = delete;
    Session& operator=(Session&&) noexcept = delete;
    /// \}

    /// \brief  schedule a new regular/stateless transfer
    ///
    /// \param request  Request description
    /// \param callback Callback to invoke upon completion/failure
    ///
    /// \return Request Id
    http::Request::Id add_transfer(http::Request request, http::Callback callback);

    /// \brief  schedule a new streaming/sse transfer
    ///
    /// \param request  Request description
    /// \param on_event Callback to invoke when an event is received
    /// \param on_close Callback to invoke when an error occurs
    ///
    /// \return Request id
    http::Request::Id add_streaming_transfer(http::Request request, http::sse::OnEventCallback on_event, http::sse::OnConnectionCloseCallback on_close);

    /// \brief  Cancel scheduled transfer
    ///
    /// Has no effect if the transfer has already ended/was removed from the session
    ///
    /// \param id Request id
    void cancel_transfer(http::Request::Id id);

    void cancel_all_transfers();

    /// \name   Inner API used by C static functions that communicate with curl
    /// \{

    /// \brief  Register for events on a specific socket/fd
    ///
    /// \param socket   Socket whose events we're interested
    /// \param read     Wehter we care about ready to read events
    /// \param write    Wehter we care about ready to write events
    void track_socket(curl_socket_t socket, bool read, bool write);

    /// \brief  Reset the general curl timer to expire in N milliseconds
    ///
    /// \param how_long when to expire (in milliseconds)
    void reset_timer(std::chrono::milliseconds how_long);

    /// \brief Cancel the ongoing timer
    void stop_timer();

    /// \brief  Unregister for events coming from a specific socket
    ///
    /// \param socket   socket we no longer care about
    void untrack_socket(curl_socket_t socket);

    /// \brief  Access the logger
    ///
    /// \return return a reference to the logger
    logging::Logger& logger();
    /// \}

    private:
    using SocketMap = std::unordered_map<curl_socket_t, mpspp::EventLoop::FDEventHandle>;
    using ContextMap = std::unordered_map<http::Request::Id, std::unique_ptr<BaseRequestContext>>;

    /// \brief Main constructor
    ///
    /// This constructor is disabled since we only want since this class must be instantiated
    /// inside a shared_ptr to work properly
    ///
    /// \param loop     Event loop pointer
    /// \param logger   Logger instance
    Session(LoopPointer loop, logging::Logger logger);

    /// \brief  Handle a request that failed to be scheduled
    ///
    /// When a request fails to be scheduled, it's callback must be invoked immediatly,
    /// the one attempting to schedule of the error
    ///
    /// \param it   pointer to the request
    /// \param rc   internal error code
    void handle_request_not_scheduled(ContextMap::iterator it, int64_t rc);

    /// \brief Clear all finished transfers, free the handles and any other associated resources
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
