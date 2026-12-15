#ifndef SPLIT_RUNTIME_FLAVOR_HPP_
#define SPLIT_RUNTIME_FLAVOR_HPP_

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "core/impressions.hpp"
#include "core/json.hpp"
#include "core/matcher.hpp"
#include "runtime/http.hpp"
#include "runtime/logger.hpp"
#include "runtime/segment_feed.hpp"
#include "runtime/snapshot_cache.hpp"
#include "runtime/storage.hpp"

namespace split::runtime {

struct CacheConfig;

// Most matching keys one client-side factory serves. Each key costs a memberships fetch on every poll
// and a share of the streaming token, so the number is bounded.
inline constexpr std::size_t kMaxClientKeys = 100;

// The standalone backend serves two products: the server-side SDK, which evaluates for any key,
// and the client-side SDK, which evaluates for one key fixed at creation (a device). Everything
// else in the runtime is shared. A Flavor is the one place that says how they differ, so the
// shared code never asks which product it is in. It is built once from the configuration (see
// `server_side/flavor.hpp` and `client_side/flavor.hpp`) and carried in `RuntimeConfig`.
//
// This follows the Dart SDK, where `splitio_server_side` and `splitio_client_side` are thin
// composition roots over a shared `splitio_commons`.

// How unique keys are reported and put back after a failed post.
class UniqueKeysFormat {
public:
    virtual ~UniqueKeysFormat() = default;

    // Path of the endpoint, relative to the events service.
    virtual const char* Path() const = 0;
    // Request bodies, each with at most `max_bulk_size` entries.
    virtual std::vector<core::Json> Bulks(core::UniqueKeysTracker::Keys keys, std::size_t max_bulk_size) const = 0;
    // Puts the keys of an undelivered body back into `tracker`. Returns how many did not fit.
    virtual std::size_t Restore(const core::Json& body, core::UniqueKeysTracker& tracker) const = 0;
};

// Memory bounds on what the recorder keeps.
struct RecordingLimits {
    // Impressions remembered to detect duplicates.
    std::size_t observer_cache_size;
    // Most impression counts kept when a post fails and they are put back.
    std::size_t restored_counts_limit;
    // Whether events waiting for a retry are also bounded by their total size.
    bool bounds_failed_events_by_size;
};

class Flavor {
public:
    virtual ~Flavor() = default;

    // Identity ------------------------------------------------------------------------------

    // Whether evaluations, impressions and events for `matching_key` belong to this SDK.
    virtual bool Serves(const std::string& matching_key) const = 0;
    // What the persistent cache is stored for: the matching key, or empty when any key is served.
    virtual std::string CacheIdentity() const = 0;

    // What is sent to the services ----------------------------------------------------------

    // Whether the SDK reports the name and address of the host.
    virtual bool ReportsHost() const = 0;
    virtual const UniqueKeysFormat& UniqueKeys() const = 0;
    // Name of the telemetry field that carries the segments refresh rate.
    virtual const char* SegmentsRateField() const = 0;
    // Parameters of the streaming authentication request.
    virtual void AddAuthQuery(Query& query) const = 0;

    // Streaming -----------------------------------------------------------------------------

    // Path of the event stream, relative to the streaming service.
    virtual const char* StreamPath() const = 0;
    // Parameters of the event stream request, given the metadata headers of the SDK.
    virtual void AddStreamQuery(Query& query, const Headers& headers) const = 0;

    // Recording -----------------------------------------------------------------------------

    virtual RecordingLimits recording_limits() const = 0;

    // Evaluation ----------------------------------------------------------------------------

    // How numeric and date rules read the attributes the application passes (see
    // `core::AttributeRules`). The client-side SDK follows the browser SDK, the server-side SDK
    // the server SDKs.
    virtual core::AttributeRules attribute_rules() const = 0;

    // Storage and synchronization -----------------------------------------------------------

    // Polling period for flags and segments when the configuration leaves it unset.
    virtual Millis DefaultPollRate() const = 0;
    // Whether the SDK raises a configured recording period to a minimum. The server-side SDK does
    // (impressions: 1 s debug, 60 s otherwise); the client-side SDK keeps any positive period.
    virtual bool EnforcesRateMinimums() const = 0;
    // How the first synchronization waits between attempts: the longest wait, and whether each
    // wait is randomized so devices that start together do not retry in step.
    struct InitialSyncRetry {
        Millis max_wait;
        bool jitter;
    };
    virtual InitialSyncRetry InitialSyncRetryPolicy() const = 0;

    virtual std::shared_ptr<InMemoryStorage> MakeStorage(FlagSetsFilter filter) const = 0;
    // Builds the persistent cache for `identity`, or null when this flavor keeps none.
    virtual std::shared_ptr<SnapshotCache> MakeCache(const CacheConfig&, const std::vector<std::string>&,
                                                     const Logger&) const {
        return nullptr;
    }
    // Builds the feed that keeps segment membership current. `http` and `base_url` reach the
    // service that serves it.
    virtual std::unique_ptr<SegmentFeed> MakeSegmentFeed(SyncContext& sync, const HttpClient& http,
                                                         const std::string& base_url,
                                                         const SdkMetadata& metadata) const = 0;
};

}  // namespace split::runtime

#endif
