#ifndef SPLIT_RUNTIME_LOCAL_BACKEND_HPP_
#define SPLIT_RUNTIME_LOCAL_BACKEND_HPP_

#include <cstdint>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/client.hpp"
#include "core/impressions.hpp"
#include "core/model.hpp"
#include "runtime/config.hpp"
#include "runtime/status.hpp"
#include "runtime/telemetry.hpp"

namespace split::runtime {

// A failed read or write against the shared store. `from_application` marks text raised by an application's
// StorageWrapper: it may quote keys, segment members or credentials, so it is kept for the caller but not logged.
class StoreError : public std::runtime_error {
public:
    explicit StoreError(const std::string& what, bool from_application = false)
        : std::runtime_error(what), from_application_(from_application) {}
    bool from_application() const noexcept { return from_application_; }

private:
    bool from_application_;
};

// What a log line may say about `e`.
inline std::string LoggableText(const std::exception& e) {
    const auto* store = dynamic_cast<const StoreError*>(&e);
    return store != nullptr && store->from_application() ? std::string("the storage wrapper raised an exception")
                                                         : std::string(e.what());
}

// A failed write that the store may have applied in part or in full (a batch that failed after
// some of it was stored, or a lost reply to a sent transaction). Writing it again could store
// data twice, so it is not retried.
class UncertainWriteError : public StoreError {
public:
    using StoreError::StoreError;
};

// A localhost definitions file that cannot be read.
class LocalhostError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// A backend that gets the rollout plan without the Harness FME cloud: the localhost file or a shared
// store that the Split Synchronizer fills. Only the server-side SDK has them. The SDK core drives
// either one through this interface and never names the implementation, so the client-side library
// does not link them.
class LocalBackend {
public:
    virtual ~LocalBackend() = default;

    // Called once, on a backend thread or the starting thread, when the backend becomes ready.
    virtual void OnReady(std::function<void()> callback) = 0;
    // Throws LocalhostError or StoreError when the backend cannot start.
    virtual void Start() = 0;
    // Stops background work and waits for it; flushes what was recorded when the backend delivers it.
    virtual void stop() = 0;

    virtual bool IsReady() const = 0;
    virtual bool BlockUntilReady(Millis timeout) const = 0;
    virtual Status status() const = 0;

    // What evaluations read.
    virtual std::shared_ptr<const core::ClientData> data() const = 0;
    virtual std::shared_ptr<TelemetryStorage> telemetry() const = 0;

    // Recording. Returns what the impression listener receives.
    virtual std::vector<core::Impression> RecordTreatment(Operation operation, std::int64_t latency_ms,
                                                          std::vector<core::DecoratedImpression> impressions) = 0;
    virtual bool RecordEvent(core::Event event, std::int64_t latency_ms) = 0;
    virtual void RecordException(Operation operation) = 0;

    // The manager's view. Throw StoreError when the store cannot be read.
    virtual std::vector<std::string> FlagNames() const = 0;
    virtual std::vector<core::Flag> AllFlags() const = 0;
};

}  // namespace split::runtime

#endif
