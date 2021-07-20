#include <chrono>
#include <thread>

#include <splitio/foundation/coreutil/tguard.hpp>
#include <splitio/foundation/logging/logging.hpp>
#include <splitio/foundation/logging/options.hpp>
#include <splitio/foundation/http/client.hpp>
#include <splitio/foundation/mpspp_curl/session.hpp>
#include <splitio/foundation/mpspp/loop.hpp>
#include <splitio/components/api/client.hpp>
#include <splitio/components/api/dtos/split_changes.hpp>
#include <splitio/components/api/splits.hpp>
#include <splitio/components/storage/inmemory/split.hpp>
#include <splitio/components/runtime/runtime.hpp>
#include <splitio/components/synchronizer/synchronizer.hpp>
#include <splitio/components/synchronizer/split_task.hpp>

#include <catch2/catch.hpp>

// using splitio::foundation::logging::Logger;
// using splitio::foundation::logging::Options;
// using splitio::foundation::logging::LogLevel;
// using splitio::components::storage::SplitStorage;
// using splitio::components::storage::InMemorySplitStorage;
// using splitio::components::synchronizer::Synchronizer;
// using splitio::components::synchronizer::config::TaskPeriods;
// using splitio::components::api::SplitApiUrls;
// using splitio::components::runtime::Runtime;

TEST_CASE("SplitSync::basic", "[synchronizer]")
{
//    Logger logger{Options{LogLevel::Debug, ""}};
//    std::string apikey{""};
//    auto runtime{Runtime<>::build(apikey, logger)};
//
//    std::shared_ptr<SplitStorage> split_storage{std::make_shared<InMemorySplitStorage>()};
//
//    TaskPeriods periods;
//    periods.split_refresh_rate = std::chrono::milliseconds{2000};
//
//    auto sync{Synchronizer<>::build(runtime, split_storage, periods)};
//
//    sync->start_periodic_fetching();
//    std::this_thread::sleep_for(std::chrono::milliseconds{10000});
//    sync->stop_periodic_fetching();
}
