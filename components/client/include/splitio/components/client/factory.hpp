#ifndef SPLITIO_COMPONENTS_CLIENT_FACTORY_HPP
#define SPLITIO_COMPONENTS_CLIENT_FACTORY_HPP

#include <chrono>
#include <splitio/foundation/logging/logging.hpp>
#include <splitio/components/synchronizer/synchronizer.hpp>
#include <splitio/components/storage/split.hpp>
#include <splitio/components/synchronizer/manager.hpp>
#include <splitio/components/client/manager.hpp>

namespace splitio {
namespace components {
namespace client {

namespace detail {
namespace policies {
    
class ClientSide
{
    protected:
    // TODO(mredolatti) implement actual storage
    using segment_storage_t = void*;
    // Segment storage goes here.
};

class ServerSide
{
    protected:
    // TODO(mredolatti) implement actual storage
    using segment_storage_t = void*;
    // Segment storage goes here.
};

} // namespace policies
} // namespace detail

template<
    typename TargetType = detail::policies::ClientSide,
    typename SyncManager = synchronizer::Manager<>
>
class Factory : public TargetType
{
    using split_storage_ptr_t = std::shared_ptr<storage::SplitStorage>;
    using logger_t = foundation::logging::Logger;

    public:
    Factory(logger_t logger, SyncManager sync_manager, split_storage_ptr_t split_storage) :
        logger_{std::move(logger)},
        sync_manager_{std::move(sync_manager)},
        manager_{std::move(split_storage)}
    {}

    static Factory build(std::string apikey);

    bool block_until_ready(std::chrono::steady_clock::duration how_long)
    {
        return sync_manager_.block_until_ready(how_long);
    }

    const Manager& manager() const
    {
        return manager_;
    }

    private:
    logger_t logger_;
    SyncManager sync_manager_;
    Manager manager_;
};

} // namespace client
} // namespace components
} // namespace splitio

#endif
