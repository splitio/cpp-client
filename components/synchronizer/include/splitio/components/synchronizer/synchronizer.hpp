#ifndef SPLITIO_COMPONENTS_SYNCHRONIZER_HPP
#define SPLITIO_COMPONENTS_SYNCHRONIZER_HPP

#include <memory>
#include <splitio/foundation/logging/logging.hpp>
#include <splitio/components/synchronizer/splits.hpp>
#include <splitio/components/storage/split.hpp>

namespace splitio {
namespace components {
namespace synchronizer {

template<typename SplitSync = SplitSynchronizer<>>
class Synchronizer
{
    using Logger = foundation::logging::Logger;
    public:

    using pointer_t = std::shared_ptr<Synchronizer>;

    using split_storage_ptr = std::shared_ptr<storage::SplitStorage>;

    template<typename ApiClient>
    Synchronizer(std::shared_ptr<ApiClient> api_client, Logger logger, split_storage_ptr split_storage) :
        split_sync_{split_storage, api::SplitFetcher<>{api_client, logger}, logger},
        logger_{std::move(logger)}
    {}

    Synchronizer() = delete;
    ~Synchronizer() = default;
    Synchronizer(const Synchronizer&) = delete;
    Synchronizer(Synchronizer&&) noexcept = default;
    Synchronizer& operator=(const Synchronizer&) = delete;
    Synchronizer& operator=(Synchronizer&&) noexcept = delete;

    /*
    static Synchronizer build(api::DefaultHttpClient, std::string apikey, Logger logger, api::SplitApiUrls ulrs,
            split_storage_ptr split_storage);
    */
    static pointer_t build(api::DefaultHttpClient, std::string apikey, Logger logger, api::SplitApiUrls ulrs,
            split_storage_ptr split_storage);

    template<typename Callable = decltype(detail::no_op)>
    void refresh_splits(int64_t target_cn = -1, Callable op = detail::no_op)
    {
        split_sync_.run(target_cn, std::move(op));
    }

    private:
    SplitSync split_sync_;
    Logger logger_;
};

} // namespace synchronizer
} // namespace components
} // namespace splitio

#endif
