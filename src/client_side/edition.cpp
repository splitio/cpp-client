#include "sdk/edition.hpp"

#include "client_side/flavor.hpp"
#include "client_side/product_config.hpp"
#include "split/version.hpp"

namespace split::detail {

namespace {

class ClientSideEditionImpl final : public Edition {
public:
    std::shared_ptr<const runtime::Flavor> MakeFlavor(const std::optional<std::string>& device_key) const override {
        return runtime::MakeClientSideFlavor(device_key.value_or(""));
    }

    const char* sdk_version() const noexcept override { return ClientSideSdkVersion(); }

    // Client-side SDKs read the cloud, never a local file or a shared store.
    RolloutPlanSource ChooseSource(const std::string& sdk_key, const ProductConfig&) const override {
        return sdk_key == "localhost" ? RolloutPlanSource::kLocalFile : RolloutPlanSource::kFmeCloud;
    }

    void Validate(const ProductConfig& product, RolloutPlanSource source, const std::optional<std::string>& device_key,
                  const std::optional<std::string>& bucketing_key, const runtime::Logger& logger) const override {
        if (source == RolloutPlanSource::kLocalFile) {
            throw SdkError(SdkError::Kind::kStart,
                           "factory instantiation: a client-side factory cannot use the localhost key");
        }
        if (!device_key || !ValidIdentity(*device_key, bucketing_key, "factory instantiation", logger)) {
            throw SdkError(SdkError::Kind::kStart, "factory instantiation: you passed an invalid device_key");
        }
        if (Own(product).device_max_response_bytes == 0) {
            throw SdkError(SdkError::Kind::kStart,
                           "factory instantiation: device_max_response_bytes must be greater than 0");
        }
    }

    // Client-side SDKs serve one key, keep an optional cache on disk, and never report the host.
    void Configure(const CommonConfig&, const ProductConfig& product, runtime::RuntimeConfig& rc,
                   core::Logs& logs) const override {
        const client_side::Config& config = Own(product);
        rc.max_response_bytes = config.device_max_response_bytes;
        if (config.device_cache) {
            if (config.device_cache->directory.empty()) {
                core::AddWarning(logs, "config: device_cache.directory is empty; the persistent cache is off.");
            } else {
                rc.cache = runtime::CacheConfig{config.device_cache->directory, config.device_cache->expiration,
                                                config.device_cache->clear_on_init, config.device_cache->prefix};
            }
        }
        rc.ip_addresses_enabled = false;
        rc.machine_name.reset();
        rc.machine_ip.reset();
    }

    std::unique_ptr<runtime::LocalBackend> MakeLocalFile(const CommonConfig&, const ProductConfig&,
                                                         const runtime::RuntimeConfig&, runtime::EventSink,
                                                         const runtime::Logger&) const override {
        throw SdkError(SdkError::Kind::kStart,
                       "factory instantiation: a client-side factory cannot use the localhost key");
    }

    std::unique_ptr<runtime::LocalBackend> MakeSharedStore(const ProductConfig&, runtime::RuntimeConfig,
                                                           const runtime::Logger&) const override {
        throw SdkError(SdkError::Kind::kStart, "factory instantiation: a client-side factory has no shared store");
    }

private:
    static const client_side::Config& Own(const ProductConfig& product) {
        return static_cast<const ClientProductConfig&>(product).config;
    }
};

}  // namespace

const Edition& ClientSideEdition() {
    static const ClientSideEditionImpl edition;
    return edition;
}

}  // namespace split::detail
