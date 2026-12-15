#ifndef SPLIT_CLIENT_SIDE_MEMBERSHIPS_HPP_
#define SPLIT_CLIENT_SIDE_MEMBERSHIPS_HPP_

#include <memory>

#include "client_side/key_registry.hpp"
#include "runtime/api.hpp"
#include "runtime/segment_feed.hpp"

namespace split::runtime {

class SyncContext;

// Client-side: the segments each served key belongs to, from `/memberships/{key}`.
std::unique_ptr<SegmentFeed> MakeClientMemberships(SyncContext& sync, std::shared_ptr<MembershipsApi> api,
                                                   std::shared_ptr<KeyRegistry> keys);

}  // namespace split::runtime

#endif
