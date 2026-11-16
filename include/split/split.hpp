#ifndef SPLIT_SPLIT_HPP_
#define SPLIT_SPLIT_HPP_

// Harness FME (Split) SDK for C++: the types the two entry points share.
//
// Include the entry point for your flavor, not this file:
//
//  - <split/server_side.hpp>, namespace split::server_side. A server-side SDK key; any key can be
//    evaluated and the key is passed on every call.
//
//        auto factory = split::server_side::SplitFactory::Create("YOUR_SDK_KEY");
//        factory.WaitUntilReady(std::chrono::seconds(10));
//        auto client = factory.client();
//        if (client.GetTreatment("user-1", "new_checkout") == "on") { ... }
//        client.Track("user-1", "user", "checkout", 42.0);
//        factory.Destroy();
//
//  - <split/client_side.hpp>, namespace split::client_side. A client-side SDK key and the key of the
//    user or device; a client is bound to its key and evaluates for it only.
//
//        auto factory = split::client_side::SplitFactory::Create("YOUR_CLIENT_KEY", "device-1");
//        auto client = factory.client();
//        client.WaitUntilReady(std::chrono::seconds(10));
//        if (client.GetTreatment("new_checkout") == "on") { ... }
//        auto other = factory.client("user-2");  // another identity, same factory and connection
//
// Both share one runtime and differ only in the flavor they select. Each factory's `Create` never
// throws: it logs the problem and returns a factory that does nothing, so a host that cannot or does
// not want to use exceptions (or that must start whatever the SDK does) can ignore the result. The
// constructor and `TryCreate` are the ways to learn why it failed, by exception or by value.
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

    // The same calls with the attributes (and options) passed by reference, so that a temporary can be passed
    // inline: GetTreatment("user-1", "flag", {{"plan", "pro"}}). Each forwards to the pointer form above.
    std::string GetTreatment(const Key& key, const std::string& flag, const Attributes& attributes,
                             const EvaluationOptions* options = nullptr) const {
        return GetTreatment(key, flag, &attributes, options);
    }
    std::string GetTreatment(const Key& key, const std::string& flag, const Attributes& attributes,
                             const EvaluationOptions& options) const {
        return GetTreatment(key, flag, &attributes, &options);
    }
    TreatmentWithConfig GetTreatmentWithConfig(const Key& key, const std::string& flag, const Attributes& attributes,
                                               const EvaluationOptions* options = nullptr) const {
        return GetTreatmentWithConfig(key, flag, &attributes, options);
    }
    TreatmentWithConfig GetTreatmentWithConfig(const Key& key, const std::string& flag, const Attributes& attributes,
                                               const EvaluationOptions& options) const {
        return GetTreatmentWithConfig(key, flag, &attributes, &options);
    }
    TreatmentDetails GetTreatmentDetails(const Key& key, const std::string& flag, const Attributes& attributes,
                                         const EvaluationOptions* options = nullptr) const {
        return GetTreatmentDetails(key, flag, &attributes, options);
    }
    TreatmentDetails GetTreatmentDetails(const Key& key, const std::string& flag, const Attributes& attributes,
                                         const EvaluationOptions& options) const {
        return GetTreatmentDetails(key, flag, &attributes, &options);
    }
    Treatments GetTreatments(const Key& key, const std::vector<std::string>& flags, const Attributes& attributes,
                             const EvaluationOptions* options = nullptr) const {
        return GetTreatments(key, flags, &attributes, options);
    }
    Treatments GetTreatments(const Key& key, const std::vector<std::string>& flags, const Attributes& attributes,
                             const EvaluationOptions& options) const {
        return GetTreatments(key, flags, &attributes, &options);
    }
    TreatmentsWithConfig GetTreatmentsWithConfig(const Key& key, const std::vector<std::string>& flags,
                                                 const Attributes& attributes,
                                                 const EvaluationOptions* options = nullptr) const {
        return GetTreatmentsWithConfig(key, flags, &attributes, options);
    }
    TreatmentsWithConfig GetTreatmentsWithConfig(const Key& key, const std::vector<std::string>& flags,
                                                 const Attributes& attributes, const EvaluationOptions& options) const {
        return GetTreatmentsWithConfig(key, flags, &attributes, &options);
    }
    Treatments GetTreatmentsByFlagSet(const Key& key, const std::string& flag_set, const Attributes& attributes,
                                      const EvaluationOptions* options = nullptr) const {
        return GetTreatmentsByFlagSet(key, flag_set, &attributes, options);
    }
    Treatments GetTreatmentsByFlagSet(const Key& key, const std::string& flag_set, const Attributes& attributes,
                                      const EvaluationOptions& options) const {
        return GetTreatmentsByFlagSet(key, flag_set, &attributes, &options);
    }
    Treatments GetTreatmentsByFlagSets(const Key& key, const std::vector<std::string>& flag_sets,
                                       const Attributes& attributes, const EvaluationOptions* options = nullptr) const {
        return GetTreatmentsByFlagSets(key, flag_sets, &attributes, options);
    }
    Treatments GetTreatmentsByFlagSets(const Key& key, const std::vector<std::string>& flag_sets,
                                       const Attributes& attributes, const EvaluationOptions& options) const {
        return GetTreatmentsByFlagSets(key, flag_sets, &attributes, &options);
    }
    TreatmentsWithConfig GetTreatmentsWithConfigByFlagSet(const Key& key, const std::string& flag_set,
                                                          const Attributes& attributes,
                                                          const EvaluationOptions* options = nullptr) const {
        return GetTreatmentsWithConfigByFlagSet(key, flag_set, &attributes, options);
    }
    TreatmentsWithConfig GetTreatmentsWithConfigByFlagSet(const Key& key, const std::string& flag_set,
                                                          const Attributes& attributes,
                                                          const EvaluationOptions& options) const {
        return GetTreatmentsWithConfigByFlagSet(key, flag_set, &attributes, &options);
    }
    TreatmentsWithConfig GetTreatmentsWithConfigByFlagSets(const Key& key, const std::vector<std::string>& flag_sets,
                                                           const Attributes& attributes,
                                                           const EvaluationOptions* options = nullptr) const {
        return GetTreatmentsWithConfigByFlagSets(key, flag_sets, &attributes, options);
    }
    TreatmentsWithConfig GetTreatmentsWithConfigByFlagSets(const Key& key, const std::vector<std::string>& flag_sets,
                                                           const Attributes& attributes,
                                                           const EvaluationOptions& options) const {
        return GetTreatmentsWithConfigByFlagSets(key, flag_sets, &attributes, &options);
    }

    // Queues an event. False when the input is invalid, the factory is destroyed or the event
    // could not be queued.
    bool Track(const std::string& key, const std::string& traffic_type, const std::string& event_type,
               std::optional<double> value = std::nullopt, const Properties* properties = nullptr) const;
    // Same as above with the properties by reference, so a temporary can be passed inline.
    bool Track(const std::string& key, const std::string& traffic_type, const std::string& event_type,
               std::optional<double> value, const Properties& properties) const {
        return Track(key, traffic_type, event_type, value, &properties);
    }

    // Sends the queued impressions, events, impression counts and unique keys now, at the same
    // time, and returns within about `timeout` even if the service does not answer: a request
    // still open then is cut off. One attempt per batch; whatever fails or is cut off stays
    // queued for the periodic delivery (a cut-off batch the service did receive may be delivered
    // a second time). Returns true when everything queued was delivered. Call it before a device
    // suspends or powers off; unlike Destroy() the SDK keeps running. Returns true without
    // sending anything in localhost and consumer modes, and false after Destroy() or while
    // consent is not Granted and data is waiting. Safe to call from any thread.
    bool Flush(std::chrono::milliseconds timeout = std::chrono::seconds(5)) const;

    // Calls `handler` when `event` fires, on the events thread. kSdkReady and kSdkReadyTimedOut
    // fire at most once; registering after kSdkReady fired calls the handler right away. Any number of
    // handlers per event are kept and called in registration order; one that throws is logged and does not
    // stop the others. Each late handler gets its own replay of an event that already fired (the earlier
    // ones are not called again). An empty handler is logged and ignored, and registering after Destroy()
    // does nothing. A handler that holds a client or factory keeps the SDK alive: call Destroy() explicitly.
    void On(SdkEvent event, EventHandler handler) const;

    // Destroys the factory this client belongs to, as the Java and Go SDKs' client.destroy() does. (The Dart
    // server-side client only flushes and closes itself; in this SDK the server-side client is a thin view over
    // the factory, so there is nothing to destroy short of the factory. The key-bound client_side::SplitClient
    // does what Dart's client does: it ends its own key.) It is const because it changes the shared factory,
    // not this handle: every copy of the handle sees the same result.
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
// Create one with server_side::SplitFactory or client_side::SplitFactory. Code that does not care
// which flavor it has, such as the OpenFeature provider, takes a Factory.
//
// Names. The Dart SDK names everything in lowerCamelCase (client(), manager(), isReady); in C++ the same
// split is by what the member is: a handle or value the factory just hands back is a snake_case noun
// (client(), manager(), status(), user_consent(), device_key()), and anything that does work or answers a
// question is PascalCase (WaitUntilReady(), IsReady(), IsDestroyed(), Destroy()).
class Factory {
public:
    // The evaluation and tracking handle.
    SplitClient client() const;
    // Read-only view of the stored flags.
    SplitManager manager() const;

    // Matching key a client_side::SplitFactory was created with; nullopt for a server-side factory.
    // To change identity, destroy this factory and create a new one.
    std::optional<std::string> device_key() const;

    // Grants, declines or defers sending impressions and events; see UserConsent. Applies to
    // standalone and device mode; localhost and consumer modes log a warning and ignore it. Once
    // Granted or Declined the status cannot return to Unknown: that call logs a warning and is ignored.
    void SetUserConsent(UserConsent consent) const;
    UserConsent user_consent() const;

    // Blocks until ready or `timeout` elapses. A timeout is recorded in telemetry, fires
    // kSdkReadyTimedOut and throws SdkError(kTimeout).
    void BlockUntilReady(std::chrono::milliseconds timeout) const;
    // The same without throwing: true when ready, false on timeout (the SDK keeps trying in the
    // background), after Destroy() and on a factory that could not be created. For a client-side
    // factory this is the readiness of its first key; see client_side::SplitClient::WaitUntilReady.
    bool WaitUntilReady(std::chrono::milliseconds timeout) const;
    // True once the first sync completed, or immediately in localhost and consumer modes.
    bool IsReady() const;
    // True after Destroy().
    bool IsDestroyed() const;
    // Readiness and sync health.
    Status status() const;

    // Flushes impressions, events and telemetry (bounded by Config::flush_timeout), stops every
    // background thread and makes all clients return control. Idempotent: a second call from another
    // thread, while the first is still flushing, blocks until the first has finished (a call from an
    // event handler or the impression listener returns at once, as waiting there could never end). A backend call
    // already in flight is not interrupted, so destroy can take longer than flush_timeout:
    // up to the HTTP request timeout, RedisConfig::socket_timeout per wait, or however long a
    // StorageWrapper call takes (a wrapper must bound its own I/O).
    //
    // The library installs no signal handler and registers no atexit hook. The Dart server-side SDK
    // installs SIGTERM and SIGINT handlers by default (`installSignalHandler`) that destroy the factory; a
    // C++ library that replaced a process-wide handler would take over a decision that belongs to the
    // application, which may already have its own, so call Destroy() from your own handler (it is safe to
    // call from a thread started by the handler, not from the signal context itself) or before main returns.
    // Until Destroy() the queued impressions and events of a process that is killed are lost.
    void Destroy() const;

protected:
    explicit Factory(std::shared_ptr<detail::Inner> inner) : inner_(std::move(inner)) {}
    const std::shared_ptr<detail::Inner>& inner() const { return inner_; }

private:
    std::shared_ptr<detail::Inner> inner_;
};

}  // namespace split

#endif
