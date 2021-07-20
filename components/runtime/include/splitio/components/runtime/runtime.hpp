#ifndef SPLITIO_COMPONENTS_RUNTIME_HPP
#define SPLITIO_COMPONENTS_RUNTIME_HPP

#include <memory>
#include <string>
#include <thread>

#include <splitio/foundation/coreutil/tguard.hpp>
#include <splitio/foundation/mpspp/loop.hpp>
#include <splitio/foundation/mpspp_curl/session.hpp>
#include <splitio/foundation/logging/logging.hpp>
#include <splitio/components/api/client.hpp>

namespace splitio {
namespace components {
namespace runtime {

/// \brief  Runtime is a container that holds lower-level building blocks used by synchronization components
///
/// The class is responsible for instantiating an event loop, an http session, client, and API wrapper
/// that are used when constructing fetchers, syncrhonizers & tasks.
/// The event loop is also used for scheduling deffered work whose latency depends on I/O or timer expirations.
///
/// \tparam EventLoop   Scheduler to use for registering I/O events & timers
/// \tparam HttpSession Http session capable of scheduling http transfers
/// \tparam HttpClient  Facade class that wraps the HttpSession hiding it's complexity
/// \tparam ApiClient   Split-Api rest client
template<
    typename EventLoop = foundation::mpspp::EventLoop, 
    typename HttpSession = foundation::mpspp_curl::Session,
    typename HttpClient = api::DefaultHttpClient,
    typename ApiClient = api::SplitApiClient<HttpClient>
>
class Runtime
{

    using loop_thread_guard = foundation::coreutil::ThreadGuard<foundation::coreutil::policies::DetachOnDestruct>;

    public:
    using loop_ptr_t = std::shared_ptr<EventLoop>;
    using http_session_ptr_t = std::shared_ptr<HttpSession>;
    using http_client_ptr_t = std::shared_ptr<HttpClient>;
    using apiclient_ptr_t = std::shared_ptr<ApiClient>;
    using logger_t = foundation::logging::Logger;

    /// \brief  Constructor
    ///
    /// \param  apikey      Apikey associated to the org/env where split is being used
    /// \param  logger      Logger instance
    /// \param  loop        EventLoop instance shared pointer
    /// \param  session     HttpSession shared pointer
    /// \param  apiclient   ApiClient shared pointer
    Runtime(std::string apikey, logger_t logger, loop_ptr_t loop, http_session_ptr_t session, apiclient_ptr_t apiclient) :
        apikey_{std::move(apikey)},
        logger_{std::move(logger)},
        loop_{std::move(loop)},
        loop_thread_{&EventLoop::start, loop_.get()},
        session_{std::move(session)},
        api_client_{std::move(apiclient)}
    {}


    /// @name Defaulted/Deleted special member functions
    ///
    /// TODO(mredolatti): Check if we need a non-defaulted destructor
    ///
    /// @{
    Runtime() = delete;
    ~Runtime() = default;
    Runtime(const Runtime&) = delete;
    Runtime(Runtime&&) noexcept = default;
    Runtime& operator=(const Runtime&) = delete;
    Runtime& operator=(Runtime&&) noexcept = default;
    /// @}

    /// \brief  Static factory method for building the Runtime with Concrete Types
    ///
    /// \param  apikey      Apikey associated to the org/env where split is being used
    /// \param  logger      Logger instance
    /// \param  urls        Split-Service URLs
    ///
    /// \return Runtime
    static Runtime build(std::string apikey, foundation::logging::Logger logger,
            api::SplitApiUrls&& urls = api::SplitApiUrls::default_values());

    /// \brief  Get the event loop
    ///
    /// \return const pointer to the (non-const) event loop
    const loop_ptr_t& loop() const
    {
        return loop_;
    }

    /// \brief  Get the http session
    ///
    /// \return const pointer to the (non-const) http session
    const http_session_ptr_t& http_session() const
    {
        return session_;
    }

    /// \brief  Get the logger
    ///
    /// \return const pointer to the (non-const) logger
    const foundation::logging::Logger& logger() const
    {
        return logger_;
    }

    /// \brief  Get the ApiClient
    ///
    /// \return const pointer to the (non-const) api-client
    const apiclient_ptr_t& api_client() const
    {
        return api_client_;
    }

    private:
    std::string apikey_;
    foundation::logging::Logger logger_;
    loop_ptr_t loop_;
    loop_thread_guard loop_thread_;
    http_session_ptr_t session_;
    apiclient_ptr_t api_client_;
};

} // namespace runtime
} // namespace components
} // namespace splitio

#endif
