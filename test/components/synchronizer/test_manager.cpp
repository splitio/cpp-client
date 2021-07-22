#include <chrono>
#include <thread>

#include <splitio/foundation/logging/logging.hpp>
#include <splitio/foundation/logging/options.hpp>
#include <splitio/components/storage/inmemory/split.hpp>
#include <splitio/components/runtime/runtime.hpp>
#include <splitio/components/synchronizer/synchronizer.hpp>
#include <splitio/components/synchronizer/manager.hpp>

#include <catch2/catch.hpp>

using splitio::foundation::logging::Logger;
using splitio::foundation::logging::Options;
using splitio::foundation::logging::LogLevel;
using splitio::components::storage::SplitStorage;
using splitio::components::storage::InMemorySplitStorage;
using splitio::components::synchronizer::Synchronizer;
using splitio::components::synchronizer::Manager;
using splitio::components::synchronizer::config::TaskPeriods;
using splitio::components::runtime::Runtime;

TEST_CASE("SynchronizationManager::basic", "[sync-manager]")
{
    Logger logger{Options{LogLevel::Info, ""}};
    std::string apikey{"abc"};
    auto runtime{Runtime<>::build(apikey, logger)};

    std::shared_ptr<SplitStorage> split_storage{std::make_shared<InMemorySplitStorage>()};

    TaskPeriods periods;
    periods.split_refresh_rate = std::chrono::milliseconds{2000};

    auto sync{Synchronizer<>::build(runtime, split_storage, periods)};

    Manager<> mgr{logger, sync, false};
    std::this_thread::sleep_for(std::chrono::milliseconds{10000});
}
