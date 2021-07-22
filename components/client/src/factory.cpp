#include "splitio/components/runtime/runtime.hpp"
#include "splitio/components/storage/inmemory/split.hpp"
#include "splitio/components/storage/split.hpp"
#include "splitio/components/synchronizer/manager.hpp"
#include "splitio/components/synchronizer/synchronizer.hpp"
#include "splitio/foundation/logging/logging.hpp"
#include "splitio/foundation/logging/options.hpp"
#include <splitio/components/client/factory.hpp>

namespace splitio {
namespace components {
namespace client {

using LogOptions = splitio::foundation::logging::Options;
using splitio::foundation::logging::LogLevel;
using splitio::components::runtime::Runtime;
using splitio::components::storage::SplitStorage;
using splitio::components::storage::InMemorySplitStorage;
using splitio::components::synchronizer::Synchronizer;
using splitio::components::synchronizer::config::TaskPeriods;

template<>
Factory<> Factory<>::build(std::string apikey)
{
    logger_t logger{foundation::logging::Options{foundation::logging::LogLevel::Info, ""}};
    auto runtime{Runtime<>::build(std::move(apikey), logger)};

    std::shared_ptr<SplitStorage> split_storage{std::make_shared<InMemorySplitStorage>()};

    TaskPeriods periods;
    periods.split_refresh_rate = std::chrono::milliseconds{2000};

    auto sync{Synchronizer<>::build(runtime, split_storage, periods)};

    return Factory{logger, synchronizer::Manager<>{logger, sync, false}, split_storage};
}

} // namespace client
} // namespace components
} // namespace splitio

