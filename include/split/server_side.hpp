#ifndef SPLIT_SERVER_SIDE_HPP_
#define SPLIT_SERVER_SIDE_HPP_

// Server-side entry point. See <split/factory.hpp> for the overview.
//
//     auto factory = split::server_side::SplitFactory::Create("YOUR_SDK_KEY");
//     factory.BlockUntilReady(std::chrono::seconds(10));
//     auto client = factory.client();
//     if (client.GetTreatment("user-1", "new_checkout") == "on") { ... }
//
// A server-side factory takes a server-side SDK key and serves any key: the key is passed on every
// call. It synchronizes with Harness and keeps definitions in memory. The SDK key "localhost" reads
// Config::split_file and sends nothing; Config::redis and Config::storage_wrapper select consumer
// mode. Use a client-side key with <split/client_side.hpp> instead; the SDK cannot tell the two
// kinds apart from the string.

#include <memory>
#include <string>

#include "split/factory.hpp"
#include "split/server_side/client.hpp"
#include "split/server_side/config.hpp"

namespace split::server_side {

class SplitFactory : public split::Factory {
public:
    // Validates the SDK key and configuration, then starts synchronization in the background.
    // Does not wait for readiness. Throws SdkError for an invalid key, an unreadable localhost
    // YAML or legacy file, or a background thread or HTTP configuration that cannot start. For a
    // host that does not use exceptions, use Create or TryCreate.
    explicit SplitFactory(const std::string& sdk_key, const Config& config = {});

    // Never throws. When the constructor would throw, the problem is logged (through
    // Config::logger, or to stderr) and the result is a factory that does nothing: IsDestroyed() is
    // true, evaluations return control, tracking returns false and nothing is sent.
    static SplitFactory Create(const std::string& sdk_key, const Config& config = {});

    // Never throws: whatever the constructor would throw comes back as the error.
    static CreateResult<SplitFactory> TryCreate(const std::string& sdk_key, const Config& config = {});

    // The evaluation and tracking handle; it takes the key on every call.
    SplitClient client() const;

private:
    explicit SplitFactory(std::shared_ptr<detail::Inner> inner) : Factory(std::move(inner)) {}
};

// How an adapter (the OpenFeature provider) evaluates through this product's factory.
inline EvaluationTarget MakeEvaluationTarget(const SplitFactory& factory) {
    return EvaluationTarget{
        factory,
        std::nullopt,
        [client = factory.client()](const std::string& key, const std::string& flag, const Attributes& attributes) {
            return detail::DetailsAccess::Get(client, Key(key), flag, &attributes);
        },
        {}};
}

}  // namespace split::server_side

#endif
