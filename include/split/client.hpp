#ifndef SPLIT_CLIENT_HPP_
#define SPLIT_CLIENT_HPP_

// Client-side SDK for devices: set-top boxes, gateways, handheld and embedded applications.
//
//     auto config = split::client::Client::DefaultConfig();
//     config.device_cache = split::Config::DeviceCacheConfig{"/var/lib/myapp/flags"};
//     split::client::Client client("CLIENT_SIDE_SDK_KEY", "device-1234", config);
//     client.On(split::SdkEvent::kSdkReadyFromCache, [](auto, auto) { /* flags usable */ });
//     client.BlockUntilReady(std::chrono::seconds(10));
//     client.SetAttribute("plan", std::string("premium"));
//     if (client.GetTreatment("new_checkout") == "on") { ... }
//     client.Track("checkout", 42.0);
//     client.Destroy();
//
// What differs from the server-side split::ServerSideFactory (include <split/split.hpp>):
//  - The client is bound to one identity (the matching key, and optionally a bucketing key). You
//    pass flag names only; there is no key per call, and no way to evaluate for someone else.
//  - It needs a *client-side* SDK key, never a server-side one.
//  - It downloads the rules once and evaluates locally, like the Harness JavaScript, Android
//    and iOS SDKs. Segment membership of the key comes from /memberships; segment member lists
//    are never downloaded. Updates arrive by streaming, with polling as the fallback.
//  - Attributes can be bound to the client (SetAttribute) and are merged into every
//    evaluation; attributes passed to a call win over bound ones.
//  - Defaults suit devices: 60 s polling, 60 s events push with the first push after 10 s, and
//    a persistent cache so the next start can evaluate at once.
//
// Both flavours share one implementation underneath; behaviour that is not listed above is
// identical, and a Client can be passed to the OpenFeature provider through factory().
//
// Every method is safe to call from any thread. Evaluation never throws.

#include <chrono>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "split/split.hpp"

namespace split::client {

// Settings of the identity a Client is bound to, beyond the Config.
struct Options {
    // Traffic type used by Track() when none is passed.
    std::string default_traffic_type = "user";
    // Optional bucketing key of the bound identity.
    std::optional<std::string> bucketing_key;
    // Keep the bound attributes between runs, in the directory of Config::device_cache (which
    // must be set). The file is private to the application and holds the attribute values in
    // clear text, so do not bind secrets. It is keyed by a hash of the identity.
    bool persistent_attributes = false;
};

// Client-side SDK bound to one identity. Copies share the same underlying state. See the file comment.
class Client {
public:
    // Device defaults: polling 60 s (flags and memberships), events push 60 s with the first
    // push after 10 s, streaming on. Set `device_cache` to persist rules between runs, and
    // adjust anything else before passing it to the constructor.
    static split::Config DefaultConfig();

    // Validates the configuration and starts synchronizing in the background; does not wait for
    // readiness. It builds a ClientSideFactory for `matching_key`. Throws SdkError for an invalid
    // key or configuration, like ClientSideFactory.
    Client(const std::string& client_side_sdk_key, const std::string& matching_key,
           const split::Config& config = DefaultConfig(), const Options& options = {});

    // The same as the constructor, without throwing: whatever it would throw comes back as the
    // error. For a host that cannot or does not want to catch exceptions. Never throws.
    static CreateResult<Client> TryCreate(const std::string& client_side_sdk_key, const std::string& matching_key,
                                          const split::Config& config = DefaultConfig(), const Options& options = {});

    // The identity this client evaluates and tracks for.
    const std::string& MatchingKey() const;

    // Treatments. Per-call `attributes` override bound attributes of the same name.
    std::string GetTreatment(const std::string& flag, const Attributes* attributes = nullptr,
                             const EvaluationOptions* options = nullptr) const;
    TreatmentWithConfig GetTreatmentWithConfig(const std::string& flag, const Attributes* attributes = nullptr,
                                               const EvaluationOptions* options = nullptr) const;
    TreatmentDetails GetTreatmentDetails(const std::string& flag, const Attributes* attributes = nullptr,
                                         const EvaluationOptions* options = nullptr) const;
    Treatments GetTreatments(const std::vector<std::string>& flags, const Attributes* attributes = nullptr,
                             const EvaluationOptions* options = nullptr) const;
    TreatmentsWithConfig GetTreatmentsWithConfig(const std::vector<std::string>& flags,
                                                 const Attributes* attributes = nullptr,
                                                 const EvaluationOptions* options = nullptr) const;
    Treatments GetTreatmentsByFlagSet(const std::string& flag_set, const Attributes* attributes = nullptr,
                                      const EvaluationOptions* options = nullptr) const;
    Treatments GetTreatmentsByFlagSets(const std::vector<std::string>& flag_sets,
                                       const Attributes* attributes = nullptr,
                                       const EvaluationOptions* options = nullptr) const;
    TreatmentsWithConfig GetTreatmentsWithConfigByFlagSet(const std::string& flag_set,
                                                          const Attributes* attributes = nullptr,
                                                          const EvaluationOptions* options = nullptr) const;
    TreatmentsWithConfig GetTreatmentsWithConfigByFlagSets(const std::vector<std::string>& flag_sets,
                                                           const Attributes* attributes = nullptr,
                                                           const EvaluationOptions* options = nullptr) const;

    // Queues an event for the bound identity. `traffic_type` defaults to
    // Options::default_traffic_type. False when the input is invalid or the event could not be
    // queued.
    bool Track(const std::string& event_type, std::optional<double> value = std::nullopt,
               const Properties* properties = nullptr,
               const std::optional<std::string>& traffic_type = std::nullopt) const;

    // Attributes bound to this client. Names must not be empty. SetAttribute returns false for
    // an invalid name; values are validated when they are evaluated, as per-call ones are.
    bool SetAttribute(const std::string& name, Value value) const;
    bool SetAttributes(const Attributes& attributes) const;
    std::optional<Value> GetAttribute(const std::string& name) const;
    Attributes GetAttributes() const;
    bool RemoveAttribute(const std::string& name) const;
    void ClearAttributes() const;

    // Sends queued impressions and events now; see SplitClient::Flush. Call it before the
    // device suspends or powers off.
    bool Flush(std::chrono::milliseconds timeout = std::chrono::seconds(5)) const;

    void SetUserConsent(UserConsent consent) const;
    UserConsent user_consent() const;

    // Same semantics as SplitClient::On; kSdkReadyFromCache fires when the persisted cache was
    // loaded, or together with kSdkReady when there was none.
    void On(SdkEvent event, EventHandler handler) const;

    // Blocks until ready or `timeout`; throws SdkError(kTimeout) on timeout, and the SDK keeps
    // trying in the background.
    void BlockUntilReady(std::chrono::milliseconds timeout) const;
    // True once the first sync completed.
    bool IsReady() const;
    // Readiness and sync health.
    Status status() const;

    // Read-only view of the stored flags.
    SplitManager Manager() const;
    // The underlying factory, for example for the OpenFeature provider.
    const ClientSideFactory& factory() const;

    // Flushes and stops everything. Idempotent. Handles stay valid and return control.
    void Destroy() const;

private:
    struct State;
    std::shared_ptr<State> state_;
};

}  // namespace split::client

#endif
