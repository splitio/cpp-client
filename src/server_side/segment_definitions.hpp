#ifndef SPLIT_SERVER_SIDE_SEGMENT_DEFINITIONS_HPP_
#define SPLIT_SERVER_SIDE_SEGMENT_DEFINITIONS_HPP_

#include <memory>

#include "runtime/api.hpp"
#include "runtime/segment_feed.hpp"

namespace split::runtime {

class SyncContext;

// Server-side: the members of every referenced segment, from `/segmentChanges`.
std::unique_ptr<SegmentFeed> MakeSegmentDefinitions(SyncContext& sync, SegmentsApi api);

}  // namespace split::runtime

#endif
