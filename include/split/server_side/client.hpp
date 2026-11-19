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
struct DetailsAccess;  // <split/factory.hpp>
}  // namespace detail

namespace server_side {

class SplitFactory;

// Evaluates flags and tracks events. Cheap to copy; every copy shares the factory.
class SplitClient {
public:
    // Treatments for `key`. Evaluation never throws; see <split/factory.hpp>.
    //
    // Every call takes the same two optional arguments, by reference, so a temporary can be passed inline:
    //   client.GetTreatment("user-1", "flag");
    //   client.GetTreatment("user-1", "flag", {{"plan", "pro"}});
    //   client.GetTreatment("user-1", "flag", attributes, {.properties = props});  // designated initializer: C++20
    // An empty `attributes` or an `options` without properties means "none". There is one form of each call and
    // no pointer form, so there is nothing to choose between and no nullptr to pass.
    std::string GetTreatment(const Key& key, const std::string& flag,
                             const Attributes& attributes = {},
                             const EvaluationOptions& options = {}) const;
    TreatmentWithConfig GetTreatmentWithConfig(const Key& key, const std::string& flag,
                                               const Attributes& attributes = {},
                                               const EvaluationOptions& options = {}) const;
    Treatments GetTreatments(const Key& key, const std::vector<std::string>& flags,
                             const Attributes& attributes = {},
                             const EvaluationOptions& options = {}) const;
    TreatmentsWithConfig GetTreatmentsWithConfig(const Key& key, const std::vector<std::string>& flags,
                                                 const Attributes& attributes = {},
                                                 const EvaluationOptions& options = {}) const;
    Treatments GetTreatmentsByFlagSet(const Key& key, const std::string& flag_set,
                                      const Attributes& attributes = {},
                                      const EvaluationOptions& options = {}) const;
    Treatments GetTreatmentsByFlagSets(const Key& key, const std::vector<std::string>& flag_sets,
                                       const Attributes& attributes = {},
                                       const EvaluationOptions& options = {}) const;
    TreatmentsWithConfig GetTreatmentsWithConfigByFlagSet(const Key& key, const std::string& flag_set,
                                                          const Attributes& attributes = {},
                                                          const EvaluationOptions& options = {}) const;
    TreatmentsWithConfig GetTreatmentsWithConfigByFlagSets(const Key& key, const std::vector<std::string>& flag_sets,
                                                           const Attributes& attributes = {},
                                                           const EvaluationOptions& options = {}) const;

    // Queues an event. False when the input is invalid, the factory is destroyed or the event could not be
    // queued. `properties` is optional and by reference, so a temporary can be passed inline:
    // client.Track("user-1", "user", "checkout", 42.0, {{"plan", "pro"}}). Empty means none; there is no
    // pointer form.
    bool Track(const std::string& key, const std::string& traffic_type, const std::string& event_type,
               std::optional<double> value = std::nullopt, const Properties& properties = {}) const;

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
    // Treatment, configuration, label, change number and error kind, logged and recorded like
    // GetTreatmentWithConfig. Not public: no other Split SDK has it, so the public surface stays that of the
    // Dart client. The OpenFeature adapter reaches it through detail::DetailsAccess (see <split/factory.hpp>).
    friend struct detail::DetailsAccess;
    TreatmentDetails GetTreatmentDetails(const Key& key, const std::string& flag,
                                         const Attributes* attributes = nullptr,
                                         const EvaluationOptions* options = nullptr) const;
    explicit SplitClient(std::shared_ptr<detail::Inner> inner) : inner_(std::move(inner)) {}
    std::shared_ptr<detail::Inner> inner_;
};

}  // namespace server_side

}  // namespace split

#endif
