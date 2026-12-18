#include "sdk/edition.hpp"

#include "sdk/inner.hpp"
#include "server_side/flavor.hpp"
#include "server_side/local_backends.hpp"
#include "server_side/pluggable.hpp"
#include "server_side/product_config.hpp"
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

    RolloutPlanSource ChooseSource(const std::string& sdk_key, const ProductConfig& product) const override {
        if (sdk_key == "localhost") return RolloutPlanSource::kLocalFile;
        const server_side::Settings& config = Own(product);
        return (config.redis || config.storage_wrapper) ? RolloutPlanSource::kSharedStore
                                                        : RolloutPlanSource::kFmeCloud;
    }

    void Validate(const ProductConfig& product, RolloutPlanSource source, const std::optional<std::string>&,
                  const std::optional<std::string>&, const runtime::Logger&) const override {
        const server_side::Settings& config = Own(product);
        if (source == RolloutPlanSource::kSharedStore && config.redis && config.storage_wrapper) {
            throw SdkError(SdkError::Kind::kStorage, "storage: set either Config::redis or Config::storage_wrapper");
        }
    }

    // A server reports its host unless told not to, and may name it.
    void Configure(const CommonSettings&, const ProductConfig& product, runtime::RuntimeConfig& rc,
                   core::Logs&) const override {
        const server_side::Settings& config = Own(product);
        rc.ip_addresses_enabled = config.ip_addresses_enabled;
        rc.machine_name = config.machine_name;
        rc.machine_ip = config.machine_ip;
    }

    std::unique_ptr<runtime::LocalBackend> MakeLocalFile(const CommonSettings& common, const ProductConfig& product,
                                                         const runtime::RuntimeConfig& rc, runtime::EventSink sink,
                                                         const runtime::Logger& logger) const override {
        const server_side::Settings& config = Own(product);
        runtime::LocalhostConfig lc;
        const std::string home = HomeDirectory();
        lc.split_file = config.split_file.empty() ? home + "/.split" : config.split_file;
        lc.segment_directory = config.segment_directory.empty() ? home : config.segment_directory;
        lc.refresh_enabled = config.localhost_refresh_enabled;
        lc.features_refresh_rate = common.features_refresh_rate.value_or(lc.features_refresh_rate);
        lc.segments_refresh_rate = common.segments_refresh_rate.value_or(lc.segments_refresh_rate);
        lc.flag_sets_filter = rc.flag_sets_filter;
        return runtime::MakeLocalFileBackend(std::move(lc), std::move(sink), logger, rc.impressions_mode);
    }

    std::unique_ptr<runtime::LocalBackend> MakeSharedStore(const ProductConfig& product, runtime::RuntimeConfig rc,
                                                           const runtime::Logger& logger) const override {
        const server_side::Settings& config = Own(product);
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

private:
    static const server_side::Settings& Own(const ProductConfig& product) {
        return static_cast<const ServerProductConfig&>(product).config;
    }
};

}  // namespace

const Edition& ServerSideEdition() {
    static const ServerSideEditionImpl edition;
    return edition;
}

}  // namespace split::detail
