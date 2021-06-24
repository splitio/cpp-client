#ifndef SPLITIO_COMPONENTS_RUNTIME_HPP
#define SPLITIO_COMPONENTS_RUNTIME_HPP

#include <memory>
#include <string>
#include <thread>

#include <splitio/foundation/mpspp/loop.hpp>
#include <splitio/foundation/mpspp_curl/session.hpp>
#include <splitio/foundation/logging/logging.hpp>
#include <splitio/components/api/client.hpp>

namespace splitio {
namespace components {
namespace runtime {

template<
    typename EventLoop = foundation::mpspp::EventLoop, 
    typename HttpSession = foundation::mpspp_curl::Session,
    typename HttpClient = api::DefaultHttpClient,
    typename ApiClient = api::SplitApiClient<HttpClient>
>
class Runtime
{
    public:
    using loop_ptr_t = std::shared_ptr<EventLoop>;
    using http_session_ptr_t = std::shared_ptr<HttpSession>;
    using http_client_ptr_t = std::shared_ptr<HttpClient>;
    using apiclient_ptr_t = std::shared_ptr<ApiClient>;
    using logger_t = foundation::logging::Logger;

    Runtime(std::string apikey, logger_t logger, loop_ptr_t loop, http_session_ptr_t session, apiclient_ptr_t apiclient) :
        apikey_{std::move(apikey)},
        logger_{std::move(logger)},
        loop_{std::move(loop)},
        session_{std::move(session)},
        api_client_{std::move(apiclient)}
    {}

    ~Runtime()
    {
        loop_thread_.join();
    }

    Runtime() = delete;
    Runtime(const Runtime&) = delete;
    Runtime(Runtime&&) noexcept = default;
    Runtime& operator=(const Runtime&) = delete;
    Runtime& operator=(Runtime&&) noexcept = default;


    static Runtime build(std::string apikey, foundation::logging::Logger logger,
            api::SplitApiUrls&& urls = api::SplitApiUrls::default_values());

    bool start_loop()
    {
        //TODO(mredolatti): Ensure this can only be called if the loop is off!
        std::thread looper{&EventLoop::start, loop_.get()};
        loop_thread_.swap(looper);
        return true;
    }

    bool stop_loop()
    {
        //TODO(mredolatti): Ensure this can only be called if the loop is on!
        loop_->stop(true);
        return true;
    }

    const loop_ptr_t& loop() const
    {
        return loop_;
    }

    const http_session_ptr_t& http_session() const
    {
        return session_;
    }

    const foundation::logging::Logger& logger() const
    {
        return logger_;
    }

    const apiclient_ptr_t& api_client() const
    {
        return api_client_;
    }

    private:
    std::string apikey_;
    foundation::logging::Logger logger_;
    loop_ptr_t loop_;
    std::thread loop_thread_;
    http_session_ptr_t session_;
    apiclient_ptr_t api_client_;
};

} // namespace runtime
} // namespace components
} // namespace splitio


#endif
