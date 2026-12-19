#ifndef SPLIT_FACTORY_HPP_
#define SPLIT_FACTORY_HPP_

// Harness FME (Split) SDK for C++, shared part: what the two products have in common. This ships
// with split_commons; include <split/server_side.hpp> or <split/client_side.hpp> for your product.
//
//  - <split/server_side.hpp>, namespace split::server_side. A server-side SDK key; any key can be
//    evaluated and the key is passed on every call.
//
//        auto factory = split::server_side::SplitFactory::Create("YOUR_SDK_KEY");
//        factory.BlockUntilReady(std::chrono::seconds(10));  // server-side only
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
//        client.On(split::SdkEvent::kSdkReady, [](auto, auto) { /* ... */ });  // no blocking wait
//        if (client.GetTreatment("new_checkout") == "on") { ... }
//        auto other = factory.client("user-2");  // another identity, same factory and connection
//
// Each factory's `Create` never throws: it logs the problem and returns a factory that does nothing,
// so a host that cannot or does not want to use exceptions (or that must start whatever the SDK
// does) can ignore the result. The constructor and `TryCreate` are the ways to learn why it failed,
// by exception or by value.
//
// Every method is safe to call from any thread. Evaluation never throws: invalid input, a
// destroyed factory or an internal error is logged and yields control (or the configured
// fallback treatment). In standalone and localhost modes evaluation reads memory only and never
// blocks on the network; in consumer modes (server_side::Config::redis, server_side::Config::set_storage_wrapper) it
// reads the store, bounded by server_side::Config::set_redis_socket_timeout or by the StorageWrapper itself. Event
// handlers and the impression listener run on a dedicated events thread.

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "split/config.hpp"
#include "split/types.hpp"
#include "split/version.hpp"

namespace split {

namespace detail {
class Inner;

// Internal. Both products' clients keep GetTreatmentDetails (treatment, config, label, change number and
// error kind) private, because no other Split SDK has it and the public API follows the Dart client. The
// OpenFeature adapter, the tests and tools/live_check reach it through this struct. Not part of the API:
// it can change or go without notice.
struct DetailsAccess {
    template <typename Client, typename... Args>
    static TreatmentDetails Get(const Client& client, Args&&... args) {
        return client.GetTreatmentDetails(std::forward<Args>(args)...);
    }
};
}  // namespace detail

// Read-only view of the stored flags. Cheap to copy.
class SplitManager {
public:
    // Names of the stored flags; empty after destroy.
    std::vector<std::string> Names() const;
    // Every stored flag; empty after destroy.
    std::vector<SplitView> Splits() const;
    // One flag, or nullopt when it does not exist, the name is invalid or after destroy.
    std::optional<SplitView> Split(const std::string& name) const;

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
// This is the part of a factory that both products share. Create one with
// server_side::SplitFactory or client_side::SplitFactory, which add the client (the server-side
// client takes the key on every call; the client-side client is bound to its key). Code that does
// not care which product it has takes a Factory by reference.
//
// Names. The Dart SDK names everything in lowerCamelCase (client(), manager(), isReady); in C++ the same
// split is by what the member is: a handle or value the factory just hands back is a snake_case noun
// (manager(), status(), user_consent()), and anything that does work or answers a question is PascalCase
// (IsReady(), IsDestroyed(), Destroy()).
class Factory {
public:
    // Read-only view of the stored flags.
    SplitManager manager() const;

    // Grants, declines or defers sending impressions and events; see UserConsent. Applies to
    // standalone and device mode; localhost and consumer modes log a warning and ignore it. Once
    // Granted or Declined the status cannot return to Unknown: that call logs a warning and is ignored.
    void SetUserConsent(UserConsent consent) const;
    UserConsent user_consent() const;

    // True once the first sync completed, or immediately in localhost and consumer modes.
    bool IsReady() const;
    // True after Destroy().
    bool IsDestroyed() const;
    // Readiness and sync health.
    Status status() const;

    // Changes the level of this factory's log lines from now on, on every thread, without restarting it. It wins over
    // Config::set_log_level and SPLIT_LOG_LEVEL, which only set the level the factory starts with; kNone turns
    // logging off and any other level turns it back on. A factory that started with INFO hidden writes its
    // environment and configuration once, before the first line written after the change. Use it to turn on DEBUG
    // while a problem happens and back off afterwards. The level of other factories does not change.
    void SetLogLevel(LogLevel level) const;
    // The level in effect now.
    LogLevel log_level() const;

    // Flushes impressions, events and telemetry (bounded by Config::set_flush_timeout), stops every
    // background thread and makes all clients return control. Idempotent: a second call from another
    // thread, while the first is still flushing, blocks until the first has finished (a call from an
    // event handler or the impression listener returns at once, as waiting there could never end). A backend call
    // already in flight is not interrupted, so destroy can take longer than flush_timeout:
    // up to the HTTP request timeout, set_redis_socket_timeout per wait, or however long a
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
