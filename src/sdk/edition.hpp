#ifndef SPLIT_SDK_EDITION_HPP_
#define SPLIT_SDK_EDITION_HPP_

#include <memory>
#include <optional>
#include <string>

#include "core/error.hpp"
#include "runtime/config.hpp"
#include "runtime/flavor.hpp"
#include "runtime/local_backend.hpp"
#include "runtime/sync.hpp"
#include "split/config.hpp"

namespace split::detail {

// What differs between the server-side and the client-side SDK, supplied by the library that is linked.
// The SDK core (`Inner`, `Sanitize`) takes an Edition and never names a product, so a program that links
// only one of them carries none of the other's code. The runtime flavor is the same kind of seam one
// level down (see `runtime::Flavor`); an Edition adds what is not about the runtime: the configuration the
// product reads and the backends only one product has.
class Edition {
public:
    virtual ~Edition() = default;

    // The flavor of a factory. `device_key` is the first key of a client-side factory.
    virtual std::shared_ptr<const runtime::Flavor> MakeFlavor(const std::optional<std::string>& device_key) const = 0;
    // The SDK identity sent as `SplitSDKVersion`.
    virtual const char* sdk_version() const noexcept = 0;
    // Applies the settings only this product reads (for example the client-side cache). Warnings go to `logs`.
    virtual void Configure(const Config& config, runtime::RuntimeConfig& rc, core::Logs& logs) const = 0;

    // Localhost mode and consumer mode. The client-side edition does not have them: its factory rejects
    // the localhost key, redis and storage_wrapper before these are asked for, and they throw SdkError.
    virtual std::unique_ptr<runtime::LocalBackend> MakeLocalFile(const Config& config, const runtime::RuntimeConfig& rc,
                                                                 runtime::EventSink sink,
                                                                 const runtime::Logger& logger) const = 0;
    virtual std::unique_ptr<runtime::LocalBackend> MakeSharedStore(const Config& config, runtime::RuntimeConfig rc,
                                                                   const runtime::Logger& logger) const = 0;
};

// The two editions, defined by the libraries that implement them.
const Edition& ServerSideEdition();
const Edition& ClientSideEdition();

}  // namespace split::detail

#endif
