#ifndef SPLIT_SERVER_SIDE_STORAGE_HPP_
#define SPLIT_SERVER_SIDE_STORAGE_HPP_

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace split {

// Consumer mode: flags, segments and rule-based segments are read from a store that the Split
// Synchronizer fills, and impressions, events, counts, unique keys and telemetry are written
// back for it to deliver. Choose it with server_side::Config::set_redis_host (or another set_redis_*
// setter) or set_storage_wrapper.

// A user-supplied store (Python storageType: pluggable, with a storage wrapper). Keys follow
// Python's pluggable layout. Values are the stored text: flag and rule-based segment
// definitions are JSON objects, flag sets JSON arrays of flag names. Every method may throw;
// the SDK treats an exception as a failed read or write that did not take effect. Called from
// any thread.
//
// The SDK writes a batch (for example impressions and their latency, or several impression
// counts) one call at a time. A batch whose first call throws is retried once. A batch that
// fails after an earlier call succeeded is not retried, so nothing is stored twice; the part not
// yet stored is dropped. A write that can throw after taking effect (for example a timeout) may
// still be stored twice when it is the first call of a batch. Delivery is not exactly once.
class StorageWrapper {
public:
    virtual ~StorageWrapper() = default;
    virtual std::optional<std::string> Get(const std::string& key) = 0;
    // Values for `keys`, in order; nullopt for missing ones.
    virtual std::vector<std::optional<std::string>> GetMany(const std::vector<std::string>& keys) = 0;
    virtual std::vector<std::string> GetKeysByPrefix(const std::string& prefix) = 0;
    // Whether the set at `key` contains `item`.
    virtual bool ItemContains(const std::string& key, const std::string& item) = 0;
    // Stores `value` at `key`, replacing any earlier value.
    virtual void Set(const std::string& key, const std::string& value) = 0;
    // Appends to the list at `key`; returns its new length.
    virtual std::int64_t PushItems(const std::string& key, const std::vector<std::string>& items) = 0;
    // Adds `delta` to the counter at `key`; returns the new value.
    virtual std::int64_t Increment(const std::string& key, std::int64_t delta) = 0;
    // Makes `key` expire after `ttl_seconds`.
    virtual void Expire(const std::string& key, std::int64_t ttl_seconds) = 0;
    // Health check; the default reads a key.
    virtual void Ping() { Get("SPLITIO.splits.till"); }
};

}  // namespace split

#endif
