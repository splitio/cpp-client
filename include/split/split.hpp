#ifndef SPLIT_SPLIT_HPP_
#define SPLIT_SPLIT_HPP_

// Harness FME (Split) SDK for C++.
//
//     split::ServerSideFactory factory("YOUR_SDK_KEY", split::Config{});
//     factory.BlockUntilReady(std::chrono::seconds(10));
//     split::SplitClient client = factory.client();
//     if (client.GetTreatment("user-1", "new_checkout") == "on") { ... }
//     client.Track("user-1", "user", "checkout", 42.0);
//     factory.Destroy();
//
// Two entry points share one runtime and differ only in the flavor they select:
//  - ServerSideFactory (also named SplitFactory) takes a server-side SDK key and serves any key.
//    It synchronizes with Harness and keeps definitions in memory. The SDK key "localhost" reads
//    Config::split_file and sends nothing; Config::redis and Config::storage_wrapper select
//    consumer mode.
//  - ClientSideFactory takes a client-side SDK key and one immutable device key, and serves only
//    that key, using membership synchronization instead of segment downloads. It does not
//    support the localhost key, redis or storage_wrapper.
//
// Every method is safe to call from any thread. Evaluation never throws: invalid input, a
// destroyed factory or an internal error is logged and yields control (or the configured
// fallback treatment). In standalone and localhost modes evaluation reads memory only and never
// blocks on the network; in consumer modes (Config::redis, Config::storage_wrapper) it reads
// the store, bounded by RedisConfig::socket_timeout or by the StorageWrapper itself. Event
// handlers and the impression listener run on a dedicated events thread.

#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "split/config.hpp"
#include "split/types.hpp"
#include "split/version.hpp"

namespace split {

namespace detail {
class Inner;
}

using Treatments = std::map<std::string, std::string>;
using TreatmentsWithConfig = std::map<std::string, TreatmentWithConfig>;

// Evaluates flags and tracks events. Cheap to copy; every copy shares the factory.
class SplitClient {
public:
    std::string GetTreatment(const Key& key, const std::string& flag, const Attributes* attributes = nullptr,
                             const EvaluationOptions* options = nullptr) const;
    TreatmentWithConfig GetTreatmentWithConfig(const Key& key, const std::string& flag,
                                               const Attributes* attributes = nullptr,
                                               const EvaluationOptions* options = nullptr) const;
    // Treatment, configuration, label, change number and error kind. Logged and recorded like
    // GetTreatmentWithConfig.
    TreatmentDetails GetTreatmentDetails(const Key& key, const std::string& flag,
                                         const Attributes* attributes = nullptr,
                                         const EvaluationOptions* options = nullptr) const;
    Treatments GetTreatments(const Key& key, const std::vector<std::string>& flags,
                             const Attributes* attributes = nullptr, const EvaluationOptions* options = nullptr) const;
    TreatmentsWithConfig GetTreatmentsWithConfig(const Key& key, const std::vector<std::string>& flags,
                                                 const Attributes* attributes = nullptr,
                                                 const EvaluationOptions* options = nullptr) const;
    Treatments GetTreatmentsByFlagSet(const Key& key, const std::string& flag_set,
                                      const Attributes* attributes = nullptr,
                                      const EvaluationOptions* options = nullptr) const;
    Treatments GetTreatmentsByFlagSets(const Key& key, const std::vector<std::string>& flag_sets,
                                       const Attributes* attributes = nullptr,
                                       const EvaluationOptions* options = nullptr) const;
    TreatmentsWithConfig GetTreatmentsWithConfigByFlagSet(const Key& key, const std::string& flag_set,
                                                          const Attributes* attributes = nullptr,
                                                          const EvaluationOptions* options = nullptr) const;
    TreatmentsWithConfig GetTreatmentsWithConfigByFlagSets(const Key& key, const std::vector<std::string>& flag_sets,
                                                           const Attributes* attributes = nullptr,
                                                           const EvaluationOptions* options = nullptr) const;

    // Queues an event. False when the input is invalid, the factory is destroyed or the event
    // could not be queued.
    bool Track(const std::string& key, const std::string& traffic_type, const std::string& event_type,
               std::optional<double> value = std::nullopt, const Properties* properties = nullptr) const;

    // Sends the queued impressions, events, impression counts and unique keys now, waiting at
    // most `timeout`, one attempt per batch; whatever fails stays queued for the periodic
    // delivery. Returns true when everything queued was delivered. Call it before a device
    // suspends or powers off; unlike Destroy() the SDK keeps running. Returns true without
    // sending anything in localhost and consumer modes, and false after Destroy() or while
    // consent is not Granted and data is waiting. Safe to call from any thread.
    bool Flush(std::chrono::milliseconds timeout = std::chrono::seconds(5)) const;

    // Calls `handler` when `event` fires, on the events thread. kSdkReady and kSdkReadyTimedOut
    // fire at most once; registering after kSdkReady fired calls the handler right away. Only
    // the first handler per event is kept; an empty handler is logged and ignored. A handler
    // that holds a client or factory keeps the SDK alive: call Destroy() explicitly.
    void On(SdkEvent event, EventHandler handler) const;

    // Destroys the factory this client belongs to.
    void Destroy() const;

private:
    friend class Factory;
    explicit SplitClient(std::shared_ptr<detail::Inner> inner) : inner_(std::move(inner)) {}
    std::shared_ptr<detail::Inner> inner_;
};

// Read-only view of the stored flags. Cheap to copy.
class SplitManager {
public:
    // Names of the stored flags; empty after destroy.
    std::vector<std::string> SplitNames() const;
    // Every stored flag; empty after destroy.
    std::vector<SplitView> Splits() const;
    // One flag, or nullopt when it does not exist, the name is invalid or after destroy.
    std::optional<SplitView> Split(const std::string& name) const;
    // Same as Factory::BlockUntilReady.
    void BlockUntilReady(std::chrono::milliseconds timeout) const;

private:
    friend class Factory;
    explicit SplitManager(std::shared_ptr<detail::Inner> inner) : inner_(std::move(inner)) {}
    std::shared_ptr<detail::Inner> inner_;
};

// What every factory offers once it exists. Keep one factory per SDK key for the life of the
// process and share it; clients and managers are handles over it, and a Factory is cheap to copy
// (copies share the SDK). The last handle to go away destroys the SDK, unless an event handler
// or the impression listener holds a handle (directly or through captured state): that cycle
// keeps the SDK and its threads running, so call Destroy() explicitly, which releases the
// callbacks. Prefer calling Destroy() before exit in every case.
//
// Create one with ServerSideFactory or ClientSideFactory. Code that does not care which flavor it
// has, such as the OpenFeature provider, takes a Factory.
class Factory {
public:
    // The evaluation and tracking handle.
    SplitClient client() const;
    // Read-only view of the stored flags.
    SplitManager Manager() const;

    // Immutable matching identity of a ClientSideFactory; nullopt for a ServerSideFactory.
    // To change identity, destroy this factory and create a new one.
    std::optional<std::string> DeviceKey() const;

    // Grants, declines or defers sending impressions and events; see UserConsent. Applies to
    // standalone and device mode; localhost and consumer modes log a warning and ignore it.
    void SetUserConsent(UserConsent consent) const;
    UserConsent user_consent() const;

    // Blocks until ready or `timeout` elapses. A timeout is recorded in telemetry, fires
    // kSdkReadyTimedOut and throws SdkError(kTimeout).
    void BlockUntilReady(std::chrono::milliseconds timeout) const;
    // True once the first sync completed, or immediately in localhost and consumer modes.
    bool IsReady() const;
    // True after Destroy().
    bool IsDestroyed() const;
    // Readiness and sync health.
    Status status() const;

    // Flushes impressions, events and telemetry (bounded by Config::flush_timeout), stops every
    // background thread and makes all clients return control. Idempotent. A backend call
    // already in flight is not interrupted, so destroy can take longer than flush_timeout:
    // up to the HTTP request timeout, RedisConfig::socket_timeout per wait, or however long a
    // StorageWrapper call takes (a wrapper must bound its own I/O).
    void Destroy() const;

protected:
    explicit Factory(std::shared_ptr<detail::Inner> inner) : inner_(std::move(inner)) {}

private:
    std::shared_ptr<detail::Inner> inner_;
};

// Server-side entry point: any key can be evaluated, and the key is passed on every call.
class ServerSideFactory : public Factory {
public:
    // Validates the SDK key and configuration, then starts synchronization in the background.
    // Does not wait for readiness. Throws SdkError for an invalid key, an unreadable localhost
    // YAML or legacy file, or a background thread or HTTP configuration that cannot start.
    explicit ServerSideFactory(const std::string& sdk_key, const Config& config = {});

    // The same, without throwing: whatever the constructor would throw comes back as the error.
    // For a host that cannot or does not want to catch exceptions. Never throws.
    static CreateResult<ServerSideFactory> TryCreate(const std::string& sdk_key, const Config& config = {});
};

// Client-side entry point for one device or user. It needs a client-side SDK key, never a
// server-side one: the SDK cannot tell them apart from the string, so choosing the right
// credential is the application's responsibility.
//
// The factory evaluates and tracks for `device_key` only. Flags come from splitChanges and the
// key's segment memberships from /memberships; no segment definitions are downloaded. Other
// matching keys get control and are not tracked. Streaming (Config::streaming_enabled)
// delivers membership and flag changes as they happen, polling is the fallback. The machine
// name and IP are never sent.
class ClientSideFactory : public Factory {
public:
    // Validates the keys and configuration, then starts synchronization in the background.
    // Does not wait for readiness. Throws SdkError for an invalid SDK key or device key, the
    // localhost key, redis or storage_wrapper (not supported on a device), a zero
    // Config::device_max_response_bytes, or a background thread or HTTP configuration that
    // cannot start.
    ClientSideFactory(const std::string& sdk_key, const std::string& device_key, const Config& config = {});

    // The same, without throwing: whatever the constructor would throw comes back as the error.
    // Never throws.
    static CreateResult<ClientSideFactory> TryCreate(const std::string& sdk_key, const std::string& device_key,
                                                     const Config& config = {});
};

// The original name of the server-side factory, kept so existing code keeps compiling.
using SplitFactory = ServerSideFactory;

}  // namespace split

#endif
