#include <splitio/foundation/coreutil/awaiter.hpp>
#include <splitio/foundation/http/request.hpp>
#include <splitio/foundation/mpspp_curl/errormap.hpp>
#include <splitio/foundation/mpspp_curl/session.hpp>

#include <thread>
#include <utility>
#include <cassert>

#include <splitio/foundation/http/callback.hpp>
#include <splitio/foundation/mpspp/loop.hpp>
#include <splitio/foundation/backports/memory.hpp>

namespace splitio {
namespace foundation {
namespace mpspp_curl {


extern "C" {
    static int sock_cb(CURL *e, curl_socket_t s, int what, void *general_data, void *sockp);
    static int multi_timer_cb(CURLM *multi, long timeout_ms, void *ptr); // NOLINT(google-runtime-int) -- Honour libcur's internal type
}

http::Request::Id detail::RequestIdGenerator::next()
{
    std::lock_guard<std::mutex> lock{mutex_};
    return next_++;
}

std::shared_ptr<Session> Session::make(const LoopPointer& loop, logging::Logger logger)
{
    std::shared_ptr<Session> session{new Session{loop, std::move(logger)}};
//    loop->on_shutdown([session]() { session->cancel_all_transfers(); });
    return session;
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

http::Request::Id Session::add_transfer(http::Request request, http::Callback callback)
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
    auto id{id_gen_.next()};
    loop_->submit(std::bind(
        [this, id](http::Request& request, http::Callback& callback, mpspp::EventLoop&) {
            connections_.emplace(id, backports::make_unique<RegularRequestContext>(id, logger_, std::move(request), shared_from_this(), std::move(callback)));

            auto it{connections_.find(id)};
            assert (it != connections_.end());

            auto rc{handle_.add_easy_handle(it->second->handle())};
            if (rc != CURLM_OK) {
                handle_request_not_scheduled(it, rc);
            }
        },
        std::move(request),
        std::move(callback),
        std::placeholders::_1
    ));
    return id;
}

http::Request::Id Session::add_streaming_transfer(http::Request request, http::sse::OnEventCallback on_event, http::sse::OnConnectionCloseCallback on_close)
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
    auto id{id_gen_.next()};
    loop_->submit(std::bind(
        [this, id](http::Request& request, http::sse::OnEventCallback& on_event, http::sse::OnConnectionCloseCallback& on_close, mpspp::EventLoop&) {
            connections_.emplace(id, backports::make_unique<StreamingRequestContext>(
                id, logger_, std::move(request), shared_from_this(), std::move(on_event), std::move(on_close))
            );

            auto it{connections_.find(id)};
            assert (it != connections_.end());
            auto rc{handle_.add_easy_handle(it->second->handle())};
            if (rc != CURLM_OK) {
                handle_request_not_scheduled(it, rc);
            }
        },
        std::move(request),
        std::move(on_event),
        std::move(on_close),
        std::placeholders::_1
    ));
    return id;
}

void Session::cancel_transfer(http::Request::Id id)
{
    loop_->submit([this, id](mpspp::EventLoop&) {
        const auto it{connections_.find(id)};
        if (it == connections_.cend()) {
            SPLITIO_LOG_WARN(logger_, "Http Session: tried to close connection with id '{}' which is not currently active. Ignoring.", id); // NOLINT
            return;
        }

        it->second->invoke_callback_failure(http::Error::Interrupted);
        handle_.remove_easy_handle(it->second->handle());
        connections_.erase(it);

    });
}


void Session::handle_request_not_scheduled(Session::ContextMap::iterator it, int64_t rc)
{
    // Special case here:
    // If the easy-handle cannot be added to the multi-handle, the request will never be executed.
    // We therefore need to remove such request from the connection map, and execute the callback
    // right away signaling an error condition. The original curl message is hidden but logged, since it's
    // nothing the user can react to.
    SPLITIO_LOG_ERROR(logger_, "Http Session - Regular Request with id '{}' could not be scheduled. Invoking callback now.", it->first); //NOLINT
    SPLITIO_LOG_DEBUG(logger_, "Http Session - Internal curl code for not scheduling the request: {}", rc); //NOLINT
    it->second->invoke_callback_failure(http::Error::RequestNotScheduled);
    connections_.erase(it);
}

void Session::clear_finished_transfers()
{
    while (auto* msg{handle_.info_read()}) {
        // As of 29/03/2021, curl specifies that the only possible message is CURLMSG_DONE.
        // There's currently no need to react to any other code.
        if(msg->msg == CURLMSG_DONE) {
            auto* prdata{EasyHandle::private_data_from_raw(msg->easy_handle)};
            if (prdata == nullptr) {
                SPLITIO_LOG_ERROR(logger_, "Curl handle with no private data reported as done. This is most likely a bug!");
                continue;
            }
            auto* context{reinterpret_cast<BaseRequestContext*>(prdata)};
            auto res{msg->data.result};
            if (res == CURLE_OK) {
                context->invoke_callback_success();
            } else {
                context->invoke_callback_failure(map_curl_status(res));
            }

            handle_.remove_easy_handle(context->handle());
            connections_.erase(context->id());
        }
    }
}

void Session::reset_timer(std::chrono::milliseconds how_long) 
{
    stop_timer();
    timer_handle_ = loop_->setup_timer(how_long, [this]() {
        CURLMcode rc = handle_.socket_action(CURL_SOCKET_TIMEOUT, 0);
        if (rc != CURLM_OK) {
            SPLITIO_LOG_ERROR(logger_, "Http Session - reset_timer - Error in curl_multi_socket_action: {}", rc); // NOLINT
        }
        clear_finished_transfers();
    });
}

void Session::stop_timer() 
{
    if (timer_handle_) {
        loop_->teardown_timer(std::move(timer_handle_));
    }
}

void Session::cancel_all_transfers()
{
    auto clear_all_transfers{[this]() {
        for (auto it{connections_.cbegin()}; it != connections_.cend(); ++it) {
            it->second->invoke_callback_failure(http::Error::Interrupted);
            handle_.remove_easy_handle(it->second->handle());
            connections_.erase(it);
        }
    }};

    if (loop_->running_thread_id() == std::this_thread::get_id()) { 
        // destroy was called from the event loop
        clear_all_transfers();
        return;
    }
    
    // destroy was called from another thread, we will submit the callable to the loop
    // and wait for it to be executed
    coreutil::Awaiter w{false};
    loop_->submit([&w, &clear_all_transfers](const mpspp::EventLoop&) {
        clear_all_transfers();
        w.set();
    });
    w.wait();
}

Session::~Session() // NOLINT(modernize-use-equals-default)
{
    cancel_all_transfers();
}

void Session::track_socket(curl_socket_t socket, bool read, bool write)
{
    auto event_handle{loop_->setup_fd(socket, read, write, [this, socket](bool read, bool write) {
            // NOTE: The log macro is the one referencing __FUNCTION__, passing the name of the enclosing functions means, instantiating a source_location
            // struct here, which i'd rather not do.
            SPLITIO_LOG_TRACE(logger_, "Http Session: Updating socket '{}' registration status. read: {} write: {}", // NOLINT(bugprone-lambda-function-name)
                    socket, read, write);
            int action{(read ? CURL_POLL_IN : 0) | (write ? CURL_POLL_OUT : 0)};
            auto ret{handle_.socket_action(socket, action)};
            if (ret != CURLM_OK) {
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
            case CURL_POLL_REMOVE: session->untrack_socket(s);            break;
            case CURL_POLL_IN:     session->track_socket(s, true, false); break;
            case CURL_POLL_OUT:    session->track_socket(s, false, true); break;
            case CURL_POLL_INOUT:  session->track_socket(s, true, true);  break;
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
