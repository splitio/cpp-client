#include "sdk/edition.hpp"

#include "sdk/inner.hpp"
#include "server_side/flavor.hpp"
#include "server_side/local_backends.hpp"
#include "server_side/pluggable.hpp"
#ifdef SPLIT_WITH_REDIS
#include "server_side/redis.hpp"
#endif
#include "split/version.hpp"

namespace split::detail {

namespace {

class ServerSideEditionImpl final : public Edition {
public:
    std::shared_ptr<const runtime::Flavor> MakeFlavor(const std::optional<std::string>&) const override {
        return runtime::MakeServerSideFlavor();
    }

    const char* sdk_version() const noexcept override { return ServerSideSdkVersion(); }

    void Configure(const Config&, runtime::RuntimeConfig&, core::Logs&) const override {}

    std::unique_ptr<runtime::LocalBackend> MakeLocalFile(const Config& config, const runtime::RuntimeConfig& rc,
                                                         runtime::EventSink sink,
                                                         const runtime::Logger& logger) const override {
        runtime::LocalhostConfig lc;
        const std::string home = HomeDirectory();
        lc.split_file = config.split_file.empty() ? home + "/.split" : config.split_file;
        lc.segment_directory = config.segment_directory.empty() ? home : config.segment_directory;
        lc.refresh_enabled = config.localhost_refresh_enabled;
        lc.features_refresh_rate = config.features_refresh_rate.value_or(lc.features_refresh_rate);
        lc.segments_refresh_rate = config.segments_refresh_rate.value_or(lc.segments_refresh_rate);
        lc.flag_sets_filter = rc.flag_sets_filter;
        return runtime::MakeLocalFileBackend(std::move(lc), std::move(sink), logger, rc.impressions_mode);
    }

    std::unique_ptr<runtime::LocalBackend> MakeSharedStore(const Config& config, runtime::RuntimeConfig rc,
                                                           const runtime::Logger& logger) const override {
        std::shared_ptr<runtime::ConsumerBackend> backend;
        std::optional<std::chrono::milliseconds> cache;
        if (config.storage_wrapper) {
            backend =
                std::make_shared<runtime::PluggableBackend>(config.storage_wrapper, config.storage_prefix, logger);
        } else {
#ifdef SPLIT_WITH_REDIS
            backend = std::make_shared<runtime::RedisBackend>(*config.redis, logger);
            if (config.redis_local_cache_enabled) cache = config.redis_local_cache_ttl;
#else
            throw SdkError(SdkError::Kind::kStorage, "storage: this SDK was built without Redis (SPLIT_REDIS=OFF)");
#endif
        }
        return runtime::MakeSharedStoreBackend(std::move(rc), std::move(backend), cache);
    }
};

}  // namespace

const Edition& ServerSideEdition() {
    static const ServerSideEditionImpl edition;
    return edition;
}

}  // namespace split::detail
