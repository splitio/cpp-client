#ifndef SPLIT_SERVER_SIDE_CLIENT_HPP_
#define SPLIT_SERVER_SIDE_CLIENT_HPP_

// The client of a server-side factory: it takes the key on every call.

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "split/config.hpp"
#include "split/types.hpp"

namespace split {

namespace detail {
class Inner;
}

namespace server_side {

class SplitFactory;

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
    friend class SplitFactory;
    explicit SplitClient(std::shared_ptr<detail::Inner> inner) : inner_(std::move(inner)) {}
    std::shared_ptr<detail::Inner> inner_;
};

}  // namespace server_side

}  // namespace split

#endif
