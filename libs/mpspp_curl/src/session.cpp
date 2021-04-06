#include <splitio/foundation/mpspp_curl/session.hpp>
#include <splitio/foundation/mpspp/loop.hpp>
#include <utility>
#include <cassert>

namespace splitio {
namespace foundation {
namespace mpspp_curl {


extern "C" {
    static int sock_cb(CURL *e, curl_socket_t s, int what, void *general_data, void *sockp);
    static int multi_timer_cb(CURLM *multi, long timeout_ms, void *ptr); // NOLINT(google-runtime-int) -- Honour libcur's internal type
}

std::shared_ptr<Session> Session::make(LoopPointer loop, logging::Logger logger)
{
    // TODO(mredolatti): see if there's some way to call make_shared with a private constructor
    return std::shared_ptr<Session>{new Session{std::move(loop), std::move(logger)}};
}

Session::Session(LoopPointer loop, logging::Logger logger) : 
    loop_{std::move(loop)},
    logger_{std::move(logger)}
{
    handle_.setopt(CURLMOPT_SOCKETFUNCTION, sock_cb);
    handle_.setopt(CURLMOPT_SOCKETDATA, this);
    handle_.setopt(CURLMOPT_TIMERFUNCTION, multi_timer_cb);
    handle_.setopt(CURLMOPT_TIMERDATA, this);
}

void Session::add_transfer(Request request, Callback callback)
{
    // Two things here:
    // 1:
    // add_transfer is intended to be run from any thread, as a means of requesting that a an HTTP Request is executed.
    // curl & event-looop logic are run in it's own thread which handles I/O blocking operations. In order to submit the request,
    // we need to signal the loop to be interrupted, pick our `closure` from the incoming queue and execute it in the correct thread.
    // Because request bodies and headers can get somewhat large, we do our best to move that that into the closure instead of copying
    // it to a new object from an old one that will be destroyed soon after.
    //
    // 2:
    // C++11 lacks lambda capture init functionality which supports moving into a lambda.
    // As a work-around we create a bind object accepts parameters as moved into, and allows them to be moved again
    // within the closure.
    loop_->submit(std::bind(
        [this](Request& request, Callback& callback, EventLoop&) {
            EasyHandle easy;
            CURL* raw{easy.raw()};
            connections_.emplace(std::piecewise_construct,
                    std::forward_as_tuple(raw), 
                    std::forward_as_tuple(std::move(easy), std::move(request), shared_from_this(), std::move(callback)));

            auto it{connections_.find(raw)};
            assert (it != connections_.end());

            auto rc{handle_.add_easy_handle(it->second.handle())};
            if (rc != CURLM_OK) {
                // Special case here:
                // If the easy-handle cannot be added to the multi-handle, the request will never be executed.
                // We therefore need to remove such request from the connection map, and execute the callback
                // right away signaling an error condition
                
                // TODO(mredolatti): LOG
                // TODO(mredolatti): Check if it's worth propagating different reasons for not scheduling the request.
                it->second.invoke_callback_failure(HttpError::RequestNotScheduled);
                connections_.erase(it);
            }
        },
        std::move(request),
        std::move(callback),
        std::placeholders::_1
    ));
}

void Session::clear_finished_transfers()
{
    while (auto* msg = handle_.info_read()) {
        // As of 29/03/2021, curl specifies that the only possible message is CURLMSG_DONE.
        // There's currently no need to react to any other code.
        if(msg->msg == CURLMSG_DONE) {
            auto res{msg->data.result};
            auto it{connections_.find(msg->easy_handle)};
            if (it == connections_.end()) {
                // TODO(mredolatti): LOG
                continue;
            }

            auto& conn{it->second};
            if (res == CURLE_OK) {
                auto response_code{conn.handle().fetch_response_status_code()};
                conn.invoke_callback_success(response_code, conn.response_body_builder().str());
            } else {
                // TODO(mredolatti): Pass proper error
                conn.invoke_callback_failure(HttpError::UnreachableHost);
            }

            handle_.remove_easy_handle(it->second.handle());
        }
        connections_.erase(msg->easy_handle);
    }
}

void Session::reset_timer(std::chrono::milliseconds how_long) 
{
    stop_timer();
    timer_handle_ = loop_->setup_timer(how_long, [this]() {
        CURLMcode rc = handle_.socket_action(CURL_SOCKET_TIMEOUT, 0);
        // TODO(mredolatti): check RC
        clear_finished_transfers();
    });
}

void Session::stop_timer() 
{
    if (timer_handle_) {
        loop_->teardown_timer(std::move(timer_handle_));
    }
}

Session::~Session() // NOLINT(modernize-use-equals-default) -- Check if we need to define this to ensure everything is cleaned up.
{
    // TODO(mredolatti)
}

void Session::track_socket(curl_socket_t socket, CURL*, bool read, bool write)
{
    auto event_handle{loop_->setup_fd(socket, read, write, [this, socket](bool read, bool write) {
            // NOTE: The log macro is the one referencing __FUNCTION__, passing the name of the enclosing functions means, instantiating a source_location
            // struct here, which i'd rather not do.
            SPLITIO_LOG_TRACE(logger_, "Http Session: Updating socket '{}' registration status. read: {} write: {}", // NOLINT(bugprone-lambda-function-name)
                    socket, read, write);
            int action{(read ? CURL_POLL_IN : 0) | (write ? CURL_POLL_OUT : 0)};
            auto ret{handle_.socket_action(socket, action)};
            if (ret != CURLM_OK) {
                // TODO(mredolatti):
                // See if we can provide better info on what went wrong, (and possibly downgrade the log level of the following statement).
                SPLITIO_LOG_ERROR(logger_, "Http Session: curl_multi_socket_action failed with code {} ", ret); // NOLINT(bugprone-lambda-function-name)
            }
            clear_finished_transfers();
        })
    };
    sockets_[socket] = std::move(event_handle);
}

void Session::untrack_socket(curl_socket_t socket) 
{
    auto it{sockets_.find(socket)};
    if (it != sockets_.end()) {
        loop_->teardown_fd(std::move(it->second));
         sockets_.erase(it);
    }
}

logging::Logger& Session::logger()
{
    return logger_;
}


extern "C" {
    static int sock_cb(CURL *e, curl_socket_t s, int what, void *general_data, void*)
    {
        const std::array<const char*, 5> whatstr{ "none", "IN", "OUT", "INOUT", "REMOVE"};
        auto* session{reinterpret_cast<Session*>(general_data)};

        SPLITIO_LOG_TRACE(session->logger(), "Http Session - Handle:{}/Socket:{} new tatus: {}", e, s, whatstr[what]);

        switch (what) {
            case CURL_POLL_REMOVE: session->untrack_socket(s);               break;
            case CURL_POLL_IN:     session->track_socket(s, e, true, false); break;
            case CURL_POLL_OUT:    session->track_socket(s, e, false, true); break;
            case CURL_POLL_INOUT:  session->track_socket(s, e, true, true);  break;
            case CURL_POLL_NONE:   break;
        }
        return 0;
    }
     
    static int multi_timer_cb(CURLM *, long timeout_ms, void *ptr) // NOLINT(google-runtime-int) -- Honour libcurl types
    {
        auto *session{reinterpret_cast<Session*>(ptr)};
        SPLITIO_LOG_TRACE(session->logger(), "Http Session - update next timer expiration to {} milliseconds", timeout_ms);
        if(timeout_ms >= 0) {
            session->reset_timer(std::chrono::milliseconds{timeout_ms});
            return 0;
        }

        session->stop_timer();
        return 0;
    }
}

} // namespace mpspp_curl
} // namespace foundation
} // namespace splitio
