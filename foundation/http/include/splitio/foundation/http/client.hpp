#ifndef SPLITIO_HTTPCLIENT_HPP
#define SPLITIO_HTTPCLIENT_HPP

#include <splitio/foundation/http/request.hpp>
#include <splitio/foundation/http/sse.hpp>
#include <splitio/foundation/http/callback.hpp>
#include <splitio/foundation/backports/type_traits.hpp>

#include <type_traits>
#include <memory>
#include <string>

namespace splitio {
namespace foundation {
namespace http {

template<typename SessionType>
class BasicHttpClient
{
    public:

    explicit BasicHttpClient(SessionType session) :
        session_{std::move(session)}
    {}

    template<typename ...SessionArguments, typename = typename std::enable_if<
        std::is_constructible<SessionType, SessionArguments...>::value &&
        !std::is_same<BasicHttpClient, typename std::decay<SessionArguments...>::type>::value
    >::type>
    explicit BasicHttpClient(SessionArguments... args) :
        session_{SessionType{std::forward<SessionArguments>(args)...}}
    {}

    template<typename FactoryMethod, typename ...FactoryArguments, typename = typename std::enable_if<
        backports::is_invocable<FactoryMethod, FactoryArguments...>::value
        && std::is_same<decltype(std::declval<FactoryMethod>()(std::declval<FactoryArguments>()...)), SessionType>::value
    >::type>
    explicit BasicHttpClient(FactoryMethod method, FactoryArguments... args) :
        session_{method(std::forward<FactoryArguments>(args)...)}
    {}

    ~BasicHttpClient() = default;
    BasicHttpClient(const BasicHttpClient&) = default;
    BasicHttpClient(BasicHttpClient&&) noexcept = default;
    BasicHttpClient& operator=(const BasicHttpClient&) = default;
    BasicHttpClient& operator=(BasicHttpClient&&) noexcept = default;

    http::Request::Id schedule(http::Request request, http::Callback callback)
    {
        return session_->add_transfer(std::move(request), std::move(callback));
    }

    http::Request::Id schedule_sse(http::Request request, http::sse::OnEventCallback on_event, http::sse::OnConnectionCloseCallback on_close)
    {
        return session_->add_streaming_transfer(std::move(request), std::move(on_event), std::move(on_close));
    }

    void cancel_transfer(http::Request::Id transfer_id)
    {
        session_->cancel_transfer(transfer_id);
    }

    private:
    SessionType session_;
};

} // namespace http
} // namespace foundation
} // namespace splitio

#endif
