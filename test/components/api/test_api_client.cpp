#include <splitio/foundation/coreutil/tguard.hpp>
#include <splitio/foundation/logging/logging.hpp>
#include <splitio/foundation/logging/options.hpp>
#include <splitio/foundation/http/client.hpp>
#include <splitio/foundation/mpspp_curl/session.hpp>
#include <splitio/foundation/mpspp/loop.hpp>
#include <splitio/components/api/client.hpp>
#include <splitio/components/api/dtos/split_changes.hpp>
#include <splitio/components/api/splits.hpp>

#include <catch2/catch.hpp>

#include <thread>
#include <chrono>

using splitio::foundation::coreutil::ThreadGuard;
using splitio::foundation::coreutil::policies::JoinOnDestruct;
using splitio::foundation::http::BasicHttpClient;
using splitio::foundation::logging::Logger;
using splitio::foundation::logging::Options;
using splitio::foundation::logging::LogLevel;
using splitio::foundation::mpspp_curl::Session;
using splitio::foundation::mpspp::EventLoop;
using splitio::components::api::BasicSplitApiClient;
// using splitio::components::api::dtos::SplitChangesDTO;


TEST_CASE("split fetcher basic usage", "[api/split-fetcher]")
{
    Logger logger{Options{LogLevel::Info, ""}};
    auto loop{std::make_shared<EventLoop>(logger)};

    // start looping on a different thread
    ThreadGuard<JoinOnDestruct> loop_tread{&EventLoop::start, loop.get()};

    auto session{Session::make(loop, logger)};

    using HttpClient = BasicHttpClient<std::shared_ptr<Session>>;
    HttpClient http_client{std::move(session)};

    using ApiClient = BasicSplitApiClient<HttpClient>;
    ApiClient split_api_client{std::move(http_client), "SOMETHING"};

    split_api_client.split_changes([](ApiClient::callback_arg_t&& response_e) {
        REQUIRE(response_e.has_result());
        const auto& response{response_e.result()};
        REQUIRE(response.body() == "asd");
    });

    std::this_thread::sleep_for(std::chrono::seconds{10});
    loop->stop(true);
}


