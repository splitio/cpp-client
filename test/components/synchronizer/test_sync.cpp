#include <memory>
#include <splitio/foundation/coreutil/tguard.hpp>
#include <splitio/foundation/logging/logging.hpp>
#include <splitio/foundation/logging/options.hpp>
#include <splitio/foundation/http/client.hpp>
#include <splitio/foundation/mpspp_curl/session.hpp>
#include <splitio/foundation/mpspp/loop.hpp>
#include <splitio/components/api/client.hpp>
#include <splitio/components/api/dtos/split_changes.hpp>
#include <splitio/components/api/splits.hpp>
#include <splitio/components/synchronizer/synchronizer.hpp>
#include <splitio/components/storage/inmemory/split.hpp>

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
using splitio::components::storage::SplitStorage;
using splitio::components::storage::InMemorySplitStorage;
using splitio::components::synchronizer::Synchronizer;
using splitio::components::api::SplitApiUrls;
// using splitio::components::api::dtos::SplitChangesDTO;


TEST_CASE("Synchronizer test", "[synchronizer]")
{

    Logger logger{Options{LogLevel::Info, ""}};
    auto loop{std::make_shared<EventLoop>(logger)};

    // start looping on a different thread
    ThreadGuard<JoinOnDestruct> loop_tread{&EventLoop::start, loop.get()};

    auto session{Session::make(loop, logger)};

    using HttpClient = BasicHttpClient<std::shared_ptr<Session>>;
    HttpClient http_client{std::move(session)};

    std::shared_ptr<SplitStorage> split_storage{std::make_shared<InMemorySplitStorage>()};

    std::string apikey{""};
    auto sync{Synchronizer<>::build(std::move(http_client), std::move(apikey), std::move(logger), 
            SplitApiUrls::default_values(), split_storage)};
    bool finished{};
    sync.refresh_splits(-1, [&finished]() { 
        finished = true; 
        REQUIRE(true);
    });

    std::this_thread::sleep_for(std::chrono::seconds{10});
    REQUIRE(finished);

    loop->stop(true);
}


