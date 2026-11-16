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

// Where a factory reads its rollout plan from; see the comment in inner.cpp. The edition decides which one
// a factory uses, because only the server-side product has the local file and shared store sources.
enum class RolloutPlanSource {
    // Downloaded from the Harness FME cloud over HTTP and kept in memory, with sync and delivery threads.
    // This serves the server-side SDK and the client-side SDK. ("Standalone mode".)
    kFmeCloud,
    // Read from a local file (JSON, YAML or the legacy `.split` format). Nothing is sent. Chosen by the SDK key
    // "localhost". ("Localhost mode".)
    kLocalFile,
    // Read from a shared store (Redis or a custom `StorageWrapper`) that an external Split Synchronizer fills.
    // The store is read on each call, on the caller's thread. ("Consumer mode".)
    kSharedStore,
};

// The settings only one product has: what `server_side::Config` and `client_side::Config` add to
// `CommonConfig`. The SDK core passes it to the Edition without looking inside, so it never names a product's
// options; each Edition knows the one type it is given.
struct ProductConfig {
    virtual ~ProductConfig() = default;
};

// Whether a client-side identity is valid: the matching key and, when there is one, the bucketing key (neither
// may be empty or longer than 250 characters). Keys are not trimmed. Problems go to `logger`.
bool ValidIdentity(const std::string& matching, const std::optional<std::string>& bucketing, const char* op,
                   const runtime::Logger& logger);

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
    // Which source this factory reads from, given its SDK key and settings.
    virtual RolloutPlanSource ChooseSource(const std::string& sdk_key, const ProductConfig& product) const = 0;
    // Throws SdkError for settings that cannot be combined or are not allowed in this product. `device_key` and
    // `bucketing_key` are the client-side identity; the SDK key itself was checked already.
    virtual void Validate(const ProductConfig& product, RolloutPlanSource source,
                          const std::optional<std::string>& device_key, const std::optional<std::string>& bucketing_key,
                          const runtime::Logger& logger) const = 0;
    // Applies the settings only this product reads (for example the client-side cache). Warnings go to `logs`.
    virtual void Configure(const CommonConfig& common, const ProductConfig& product, runtime::RuntimeConfig& rc,
                           core::Logs& logs) const = 0;

    // Localhost mode and consumer mode. The client-side edition does not have them: `Validate` rejects the
    // localhost key before these are asked for, and they throw SdkError.
    virtual std::unique_ptr<runtime::LocalBackend> MakeLocalFile(const CommonConfig& common,
                                                                 const ProductConfig& product,
                                                                 const runtime::RuntimeConfig& rc,
                                                                 runtime::EventSink sink,
                                                                 const runtime::Logger& logger) const = 0;
    virtual std::unique_ptr<runtime::LocalBackend> MakeSharedStore(const ProductConfig& product,
                                                                   runtime::RuntimeConfig rc,
                                                                   const runtime::Logger& logger) const = 0;
};

// The two editions, defined by the libraries that implement them.
const Edition& ServerSideEdition();
const Edition& ClientSideEdition();

}  // namespace split::detail

#endif
