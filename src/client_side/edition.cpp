#include "sdk/edition.hpp"

#include "client_side/flavor.hpp"
#include "split/version.hpp"

namespace split::detail {

namespace {

class ClientSideEditionImpl final : public Edition {
public:
    std::shared_ptr<const runtime::Flavor> MakeFlavor(const std::optional<std::string>& device_key) const override {
        return runtime::MakeClientSideFlavor(device_key.value_or(""));
    }

    const char* sdk_version() const noexcept override { return ClientSideSdkVersion(); }

    // Client-side SDKs serve one key, keep an optional cache on disk, and never report the host.
    void Configure(const Config& config, runtime::RuntimeConfig& rc, core::Logs& logs) const override {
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

    std::unique_ptr<runtime::LocalBackend> MakeLocalFile(const Config&, const runtime::RuntimeConfig&,
                                                         runtime::EventSink, const runtime::Logger&) const override {
        throw SdkError(SdkError::Kind::kStart,
                       "factory instantiation: a client-side factory cannot use the localhost key");
    }

    std::unique_ptr<runtime::LocalBackend> MakeSharedStore(const Config&, runtime::RuntimeConfig,
                                                           const runtime::Logger&) const override {
        throw SdkError(SdkError::Kind::kStart,
                       "factory instantiation: a client-side factory cannot use redis or storage_wrapper");
    }
};

}  // namespace

const Edition& ClientSideEdition() {
    static const ClientSideEditionImpl edition;
    return edition;
}

}  // namespace split::detail
