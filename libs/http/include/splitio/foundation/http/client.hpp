#ifndef SPLITIO_HTTPCLIENT_HPP
#define SPLITIO_HTTPCLIENT_HPP

#include <memory>
#include <string>
#include <map>

#include <splitio/foundation/http/request.hpp>
#include <splitio/foundation/http/callback.hpp>

namespace splitio {
namespace foundation {
namespace http {

template<typename Engine, typename ...EngineArgs>
class BasicHttpClient
{

    public:
    BasicHttpClient(EngineArgs... args);
    BasicHttpClient(const BasicHttpClient&) = delete;
    BasicHttpClient(BasicHttpClient&&) = default;
    BasicHttpClient& operator=(const BasicHttpClient&) = delete;
    BasicHttpClient& operator=(BasicHttpClient&&) = default;
    ~BasicHttpClient() = default;

    void execute_request(Request, Callback);

    private:
    using EngineVarType = decltype(Engine::create(std::declval<EngineArgs>...));
    EngineVarType engine_;
};

template<typename Engine, typename ...EngineArgs>
BasicHttpClient<Engine, EngineArgs...>::BasicHttpClient(EngineArgs... args) :
    engine_{std::forward<EngineArgs...>(args...)}
{}

template<typename Engine, typename ...EngineArgs>
void BasicHttpClient<Engine, EngineArgs...>::execute_request(Request request, Callback, callback)
{
    engine_->accept(request, callback);
}

} // namespace http
} // namespace foundation
} // namespace splitio

#endif
