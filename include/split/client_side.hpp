#ifndef SPLIT_CLIENT_SIDE_HPP_
#define SPLIT_CLIENT_SIDE_HPP_

// Client-side entry point for a device or user. See <split/factory.hpp> for the overview.
//
//     auto factory = split::client_side::SplitFactory::Create("YOUR_CLIENT_SIDE_KEY", "device-1");
//     auto client = factory.client();
//     client.On(split::SdkEvent::kSdkReady, [](auto, auto) { /* flags usable for device-1 */ });
//     client.WaitUntilReady(std::chrono::seconds(10));
//     if (client.GetTreatment("new_checkout") == "on") { ... }
//     client.Track("user", "checkout", 42.0);
//
//     auto other = factory.client("user-2");   // a second identity on the same factory
//
// It needs a client-side SDK key, never a server-side one. The flags come from splitChanges once and
// are evaluated locally; the segments a key belongs to come from /memberships, and no segment
// definitions are downloaded. Streaming (Config::streaming_enabled) delivers flag and membership
// changes as they happen, and polling is the fallback. The machine name and IP are never sent.
// Config::device_cache keeps the first key's flags and memberships between runs, so the next start can
// evaluate at once (kSdkReadyFromCache). The "localhost" SDK key is not supported; Redis and a storage
// wrapper exist only in server_side::Config.
//
// Defaults. A device is not a phone, so some defaults follow the Dart and JavaScript client SDKs and differ
// from the Harness mobile (Android and iOS) SDKs: flags and memberships poll every 60 s (Android: 3600 s and
// 1800 s), and the queues hold 10,000 impressions and 10,000 events
// (mobile: 30,000 impressions; events 10,000 on Android, 500 in JavaScript). There is no background pause: a
// box has no app lifecycle, so Config::sync_enabled and Flush() are the controls. Config::ready_timeout is
// 10 s. Everything can be set in Config; docs/client-side-parity.md lists each difference.
//
// Like the Dart, JavaScript and Java client SDKs, one factory serves several keys: factory.client(key)
// starts serving `key` and returns a client bound to it. The flags, the connection and the streaming
// channel are shared; the memberships, the readiness and the events are per key. A key is ready, and
// evaluates, when the flags are loaded and its own memberships are. Until then the client returns
// control and records an impression labeled "not ready"; the by-flag-set calls (GetTreatmentsByFlagSet and
// its variants) instead return an empty map and record nothing.
//
// Keys. A key is the matching key and, optionally, a bucketing key. Both are validated, by the factory
// constructor and by factory.client(key): neither may be empty or longer than 250 characters. Keys are not
// trimmed ("  a " and "a" are different keys); a key of only whitespace counts as empty and is rejected.
// (Dart trims; the Harness documentation is silent, so this SDK keeps the key exactly as given, as the Python
// SDK does, and trimming would silently change which user a key buckets as. Decision: no trim.)
// An evaluation with a key over 250 characters returns control, logs an error and records no impression.
//
// Limit. Each factory serves at most 100 keys at a time (the first one included), because every key costs a
// memberships fetch per poll and a share of the streaming token. Asking for the 101st logs an error and
// returns a client that does nothing, as for an invalid key; nothing else is affected. Destroying a client
// (Destroy()) frees its slot.
//
// Readiness timeout. Config::ready_timeout starts when the factory is created and fires kSdkReadyTimedOut
// for each key that is not ready by then, whether or not anyone waits; see Config::ready_timeout. The client
// that a factory hands out for an invalid key, or past the key limit, is a NoOp client: it never fires
// kSdkReadyTimedOut (Dart fires it after the timeout and never fires ready), because there is nothing to wait
// for; its On() is ignored and WaitUntilReady() returns false at once.
//
// Differences from the other SDKs, each on purpose:
//  - HTTP 408 and 429 are retried like a 5xx, as the Dart SDK does (it classes them as transient). The Thin
//    clients spec lists 429 among the statuses that are not retried, but it is written for the remote-evaluator
//    thin client; for a local-evaluation SDK a 429 means "slow down", and giving up would leave the device
//    without data. Every other 4xx is not retried.
//  - A batch of impressions or events that failed to post is kept and sent again at the next flush until it is
//    delivered or the queue bound drops it (Dart retries a failed batch once, then drops it). That includes a
//    401 or 403, which keeps the batch and posts once per flush: the key may be accepted later. Other 4xx
//    responses drop the batch.
//  - A late handler is replayed the readiness events it missed; see On(). The JavaScript documentation says a
//    listener attached after an event is never called; the SDK events specification and Dart replay, and so
//    does this SDK.
//  - SplitSDKClientKey (the last four characters of the SDK key) is sent on the streaming (SSE) connection,
//    as a header and in the URL, and nowhere else: not on the REST calls. The Python and Rust SDKs this one
//    follows send it the same way on their stream; the Dart, Go and Java clients do not mention it. It is not
//    verified against the live service.

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "split/client_side/config.hpp"
#include "split/factory.hpp"

namespace split::client_side {

// Evaluates and tracks for one key. Cheap to copy; every copy shares the factory. Handles obtained for
// the same key share one registration: destroying one with Destroy() ends it for all of them.
class SplitClient {
public:
    // The key this client is bound to.
    const Key& key() const { return key_; }

    // Treatments for the bound key. Evaluation never throws; see <split/factory.hpp>.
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

    // The same calls with the attributes (and options) passed by reference, so that a temporary can be passed
    // inline: GetTreatment("flag", {{"plan", "pro"}}). Each forwards to the pointer form above.
    std::string GetTreatment(const std::string& flag, const Attributes& attributes,
                             const EvaluationOptions* options = nullptr) const {
        return GetTreatment(flag, &attributes, options);
    }
    std::string GetTreatment(const std::string& flag, const Attributes& attributes,
                             const EvaluationOptions& options) const {
        return GetTreatment(flag, &attributes, &options);
    }
    TreatmentWithConfig GetTreatmentWithConfig(const std::string& flag, const Attributes& attributes,
                                               const EvaluationOptions* options = nullptr) const {
        return GetTreatmentWithConfig(flag, &attributes, options);
    }
    TreatmentWithConfig GetTreatmentWithConfig(const std::string& flag, const Attributes& attributes,
                                               const EvaluationOptions& options) const {
        return GetTreatmentWithConfig(flag, &attributes, &options);
    }
    TreatmentDetails GetTreatmentDetails(const std::string& flag, const Attributes& attributes,
                                         const EvaluationOptions* options = nullptr) const {
        return GetTreatmentDetails(flag, &attributes, options);
    }
    TreatmentDetails GetTreatmentDetails(const std::string& flag, const Attributes& attributes,
                                         const EvaluationOptions& options) const {
        return GetTreatmentDetails(flag, &attributes, &options);
    }
    Treatments GetTreatments(const std::vector<std::string>& flags, const Attributes& attributes,
                             const EvaluationOptions* options = nullptr) const {
        return GetTreatments(flags, &attributes, options);
    }
    Treatments GetTreatments(const std::vector<std::string>& flags, const Attributes& attributes,
                             const EvaluationOptions& options) const {
        return GetTreatments(flags, &attributes, &options);
    }
    TreatmentsWithConfig GetTreatmentsWithConfig(const std::vector<std::string>& flags, const Attributes& attributes,
                                                 const EvaluationOptions* options = nullptr) const {
        return GetTreatmentsWithConfig(flags, &attributes, options);
    }
    TreatmentsWithConfig GetTreatmentsWithConfig(const std::vector<std::string>& flags, const Attributes& attributes,
                                                 const EvaluationOptions& options) const {
        return GetTreatmentsWithConfig(flags, &attributes, &options);
    }
    Treatments GetTreatmentsByFlagSet(const std::string& flag_set, const Attributes& attributes,
                                      const EvaluationOptions* options = nullptr) const {
        return GetTreatmentsByFlagSet(flag_set, &attributes, options);
    }
    Treatments GetTreatmentsByFlagSet(const std::string& flag_set, const Attributes& attributes,
                                      const EvaluationOptions& options) const {
        return GetTreatmentsByFlagSet(flag_set, &attributes, &options);
    }
    Treatments GetTreatmentsByFlagSets(const std::vector<std::string>& flag_sets, const Attributes& attributes,
                                       const EvaluationOptions* options = nullptr) const {
        return GetTreatmentsByFlagSets(flag_sets, &attributes, options);
    }
    Treatments GetTreatmentsByFlagSets(const std::vector<std::string>& flag_sets, const Attributes& attributes,
                                       const EvaluationOptions& options) const {
        return GetTreatmentsByFlagSets(flag_sets, &attributes, &options);
    }
    TreatmentsWithConfig GetTreatmentsWithConfigByFlagSet(const std::string& flag_set, const Attributes& attributes,
                                                          const EvaluationOptions* options = nullptr) const {
        return GetTreatmentsWithConfigByFlagSet(flag_set, &attributes, options);
    }
    TreatmentsWithConfig GetTreatmentsWithConfigByFlagSet(const std::string& flag_set, const Attributes& attributes,
                                                          const EvaluationOptions& options) const {
        return GetTreatmentsWithConfigByFlagSet(flag_set, &attributes, &options);
    }
    TreatmentsWithConfig GetTreatmentsWithConfigByFlagSets(const std::vector<std::string>& flag_sets,
                                                           const Attributes& attributes,
                                                           const EvaluationOptions* options = nullptr) const {
        return GetTreatmentsWithConfigByFlagSets(flag_sets, &attributes, options);
    }
    TreatmentsWithConfig GetTreatmentsWithConfigByFlagSets(const std::vector<std::string>& flag_sets,
                                                           const Attributes& attributes,
                                                           const EvaluationOptions& options) const {
        return GetTreatmentsWithConfigByFlagSets(flag_sets, &attributes, &options);
    }

    // Queues an event for the bound key. False when the input is invalid, the factory is destroyed or
    // the event could not be queued.
    bool Track(const std::string& traffic_type, const std::string& event_type,
               std::optional<double> value = std::nullopt, const Properties* properties = nullptr) const;
    // Same as above with the properties by reference, so a temporary can be passed inline.
    bool Track(const std::string& traffic_type, const std::string& event_type, std::optional<double> value,
               const Properties& properties) const {
        return Track(traffic_type, event_type, value, &properties);
    }

    // Sends the queued impressions, events and counts of the whole factory now (they share one recorder, so
    // this is not limited to this key); see server_side::SplitClient::Flush.
    bool Flush(std::chrono::milliseconds timeout = std::chrono::seconds(5)) const;

    // Calls `handler` on the events thread when `event` fires for this key. kSdkReady fires when the flags
    // and this key's memberships are loaded; kSdkUpdate fires on flag changes and on changes to this key's
    // memberships only, not on another key's. kSdkReadyFromCache concerns the first key. Any number of
    // handlers per event are kept for this key and called in registration order; one that throws is logged
    // and does not stop the others. Registering after kSdkReady (or kSdkReadyFromCache, or
    // kSdkReadyTimedOut while the key is not ready) fired calls that handler right away, and only that one.
    // kSdkUpdate is never replayed. What is replayed, to each late handler alone: kSdkReady, and
    // kSdkReadyFromCache once it has fired (also when it fired together with kSdkReady); kSdkReadyTimedOut
    // only while the key is not ready. (The JavaScript documentation says a listener attached afterwards is
    // never called; the SDK events specification and Dart replay, and this SDK follows them.) Registering
    // after Destroy() does nothing. A handler that holds a client
    // or factory keeps the SDK alive: call Destroy() explicitly.
    void On(SdkEvent event, EventHandler handler) const;

    // Blocks until this key is ready or `timeout` elapses. False on timeout (the SDK keeps trying in the
    // background and kSdkReadyTimedOut fires for this key), after Destroy() and for a client that could
    // not be created. The Dart client has no blocking wait (it has whenReady() and events); this, like
    // SplitFactory::BlockUntilReady which throws instead of returning false, is an extra for C++ callers.
    // It is independent of Config::ready_timeout, which fires the event without any waiter.
    bool WaitUntilReady(std::chrono::milliseconds timeout) const;
    // True once kSdkReady has fired (or would fire) for this key: the flags are synchronized and this key's
    // memberships are loaded. It agrees with WaitUntilReady and with Factory::IsReady. Definitions served
    // from Config::device_cache (kSdkReadyFromCache) do not make it true, although evaluations already use
    // them.
    bool IsReady() const;

    // Sends the factory's queued impressions and events (up to Config::flush_timeout; the recorder is
    // shared, so the data of other keys goes too, as in the Dart client), then stops serving this key: its
    // memberships and handlers are dropped and later calls return control. The factory's first key lives as
    // long as the factory, so on that client this does nothing; call SplitFactory::Destroy() to end
    // everything.
    //
    // Asking factory.client(key) for a destroyed key serves it again, from scratch: a new registration, its
    // memberships fetched again, a fresh readiness window. (Dart keeps the destroyed client cached and
    // dead; this SDK deliberately does not.) Handles of the same key share the registration, so a handle
    // destroyed earlier works again once the key is re-created.
    void Destroy() const;

private:
    friend class SplitFactory;
    SplitClient(std::shared_ptr<detail::Inner> inner, Key key) : inner_(std::move(inner)), key_(std::move(key)) {}
    std::shared_ptr<detail::Inner> inner_;
    Key key_;
};

class SplitFactory : public split::Factory {
public:
    // Validates the keys and configuration, then starts synchronization in the background. Does not wait
    // for readiness. `key` is the first key the factory serves: it is the one the factory waits for,
    // persists and reports readiness by. Throws SdkError for an invalid SDK key or key, the "localhost" SDK
    // key (not supported on a device), a zero Config::device_max_response_bytes, or a
    // background thread or HTTP configuration that cannot start. For a host that does not use exceptions,
    // use Create or TryCreate.
    SplitFactory(const std::string& sdk_key, const Key& key, const Config& config = {});

    // Never throws. When the constructor would throw, the problem is logged (through Config::logger, or to
    // stderr) and the result is a factory that does nothing: IsDestroyed() is true, its clients return
    // control, tracking returns false and nothing is sent.
    static SplitFactory Create(const std::string& sdk_key, const Key& key, const Config& config = {});

    // Never throws: whatever the constructor would throw comes back as the error.
    static CreateResult<SplitFactory> TryCreate(const std::string& sdk_key, const Key& key, const Config& config = {});

    // The client of the key the factory was created with.
    SplitClient client() const;
    // The client of another key. The key starts being served: its memberships are fetched in the
    // background and the streaming connection is renewed to cover it. Returns at once; use
    // SplitClient::WaitUntilReady to wait. Asking again for a served key returns a handle to the same
    // registration. An invalid key (see "Keys" above), a factory serving 100 keys or a destroyed factory
    // logs an error and returns a client that does nothing, like a failed Create; all of them share one
    // such client per factory. Never throws.
    SplitClient client(const Key& key) const;

private:
    SplitFactory(std::shared_ptr<detail::Inner> inner, Key first_key)
        : Factory(std::move(inner)), first_key_(std::move(first_key)) {}
    Key first_key_;
};

// How an adapter (the OpenFeature provider) evaluates through this product's factory: for its bound key only.
inline EvaluationTarget MakeEvaluationTarget(const SplitFactory& factory) {
    const SplitClient client = factory.client();
    return EvaluationTarget{factory, client.key().matching_key,
                            [client](const std::string&, const std::string& flag, const Attributes& attributes) {
                                return client.GetTreatmentDetails(flag, &attributes);
                            }};
}

}  // namespace split::client_side

#endif
