#ifndef SPLIT_RUNTIME_SEGMENT_FEED_HPP_
#define SPLIT_RUNTIME_SEGMENT_FEED_HPP_

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "client_side/key_registry.hpp"
#include "runtime/api.hpp"
#include "runtime/storage.hpp"

namespace split::runtime {

class SyncContext;

// Updates to the memberships of one key a client-side SDK serves. Streaming reaches them through
// `SegmentFeed::membership_feeds()`; the server-side feed has none.
class MembershipFeed {
public:
    virtual ~MembershipFeed() = default;

    // The key whose memberships are kept.
    virtual const std::string& key() const = 0;

    // Fetches and stores the memberships. One fetch at a time, each applied before the next
    // starts, so an older response never replaces a newer one. A failure keeps what is stored.
    // `till` bypasses the CDN when the response is older than that change number; `revalidate`
    // asks the CDN to revalidate, as streaming-triggered fetches do. True on success.
    virtual bool Synchronize(std::optional<std::int64_t> till, bool revalidate) = 0;

    // Applies an instant update (KeyList or SegmentRemoval) to the stored memberships. False when
    // there is nothing to apply it to (not fetched yet) or the update is not newer than what is
    // stored; the caller then fetches instead.
    virtual bool ApplyDelta(bool large, const std::vector<std::string>& added, const std::vector<std::string>& removed,
                            std::int64_t change_number) = 0;

    // Change number of the stored memberships of one namespace; nullopt when none are stored or
    // the service gave none.
    virtual std::optional<std::int64_t> ChangeNumber(bool large) const = 0;
};

// Keeps current the data that answers "is this key in that segment". It is the one part of
// synchronization that differs between the server-side SDK (downloads the members of every
// referenced segment) and the client-side SDK (downloads the memberships of its own key).
// Implementations live in `segment_feed.cpp`; `Flavor::MakeSegmentFeed` picks one.
class SegmentFeed {
public:
    virtual ~SegmentFeed() = default;

    // The segment part of the initial synchronization. Throws SyncError when the SDK cannot be
    // ready without it; otherwise logs a warning on failure.
    virtual void SynchronizeInitial() = 0;

    // Synchronizes the given segments, or every referenced one. True when all succeeded.
    virtual bool Synchronize(std::optional<NameSet> names) = 0;

    // Synchronizes one segment, bypassing the CDN when `till` is not reached. False when the
    // feed has no segment of that kind to fetch. Throws ApiError.
    virtual bool SynchronizeOne(const std::string& name, std::optional<std::int64_t> till) = 0;

    // Called after flags were synchronized with the segments they reference; fetches those not
    // stored yet.
    virtual void SynchronizeNew(NameSet referenced) = 0;

    // The membership feeds of a client-side feed, one per served key; empty for a server-side one.
    virtual std::vector<std::shared_ptr<MembershipFeed>> membership_feeds() { return {}; }

    // Client-side feeds serve several keys. The first, given at creation, is the one the initial
    // synchronization waits for; the others are fetched in the background.
    //
    // Starts serving `key`: its memberships are fetched, retrying with backoff, until they arrive.
    // False when the key is already served, the limit is reached, the feed has stopped, or the
    // feed is not a client-side one.
    virtual bool AddKey(const std::string&) { return false; }
    // Stops serving `key` and forgets its memberships. False for the first key, for an unknown
    // key and for a server-side feed.
    virtual bool RemoveKey(const std::string&) { return false; }
    // Calls `callback` with the key, on a sync thread, when the memberships of a key arrive from the
    // service for the first time. Set before synchronization starts.
    virtual void OnMembershipsLoaded(std::function<void(const std::string&)>) {}
    // Changes whenever the set of served keys changes; streaming reconnects to cover the new set.
    virtual std::uint64_t keys_version() const { return 0; }
    // Ends the background fetches and waits for them. Call after the stop signal.
    virtual void Stop() {}
};

// Server-side: the members of every referenced segment, from `/segmentChanges`.
std::unique_ptr<SegmentFeed> MakeSegmentDefinitions(SyncContext& sync, SegmentsApi api);

// Client-side: the segments each served key belongs to, from `/memberships/{key}`.
std::unique_ptr<SegmentFeed> MakeClientMemberships(SyncContext& sync, std::shared_ptr<MembershipsApi> api,
                                                   std::shared_ptr<KeyRegistry> keys);

}  // namespace split::runtime

#endif
