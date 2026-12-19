#include "server_side/segment_definitions.hpp"

#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <system_error>
#include <thread>

#include "runtime/sync.hpp"
#include "runtime/thread_start.hpp"

namespace split::runtime {

namespace {

// Server-side. Downloads the members of every segment the stored flags reference.
class SegmentDefinitions final : public SegmentFeed {
public:
    SegmentDefinitions(SyncContext& sync, SegmentsApi api) : sync_(sync), api_(std::move(api)) {}

    void SynchronizeInitial() override {
        if (!Synchronize(std::nullopt)) {
            sync_.logger().Warning("Some segments could not be synchronized; the next poll tries again.");
        }
    }

    bool Synchronize(std::optional<NameSet> names) override {
        const NameSet all = names ? std::move(*names) : sync_.storage().snapshot()->ReferencedSegmentNames();
        const std::vector<std::string> work(all.begin(), all.end());
        std::atomic<std::size_t> next{0};
        std::atomic<bool> all_ok{true};
        auto worker = [&] {
            for (std::size_t i = next++; i < work.size(); i = next++) {
                bool ok = false;
                try {
                    ok = SynchronizeOne(work[i], std::nullopt);
                } catch (const ApiError&) {
                    ok = false;  // FetchUntil logged it
                } catch (const std::exception& e) {
                    sync_.logger().Error("Synchronizing segment " + work[i] + " failed (" + e.what() + ").");
                    ok = false;
                }
                if (!ok) all_ok = false;
            }
        };
        const std::size_t threads = std::min(kMaxSegmentWorkers, work.size());
        std::vector<std::thread> pool;
        pool.reserve(threads > 0 ? threads - 1 : 0);
        for (std::size_t t = 1; t < threads; ++t) {
            try {
                pool.push_back(runtime::StartThread(worker));
            } catch (const std::system_error&) {
                break;  // The threads that did start and this one share the queue: nothing is left undone.
            }
        }
        worker();
        for (auto& t : pool) t.join();
        if (all_ok) sync_.health().RecordSuccess(Resource::kSegments);
        return all_ok;
    }

    bool SynchronizeOne(const std::string& name, std::optional<std::int64_t> till) override {
        unsigned remaining = 0;
        FetchOptions options;
        options.cache_control = true;
        const auto [ok, cn] = Attempt(name, options, till, remaining);
        if (ok) return true;
        options.till = cn;
        const bool bypassed = Attempt(name, options, till, remaining).first;
        if (!bypassed) {
            sync_.logger().Warning(
                "Segment " + name + " did not reach " +
                (till ? "change number " + std::to_string(*till) : std::string("the latest change number")) +
                " after " + std::to_string(sync_.timings().on_demand_retries - remaining) +
                " attempts with the CDN bypassed; the next poll or update tries again.");
        }
        return bypassed;
    }

    void SynchronizeNew(NameSet referenced) override {
        const auto snapshot = sync_.storage().snapshot();
        NameSet fresh;
        for (const auto& name : referenced) {
            if (!snapshot->SegmentChangeNumber(name)) fresh.insert(name);
        }
        if (fresh.empty()) return;
        std::string list;
        for (const auto& name : fresh) list += (list.empty() ? "" : ", ") + name;
        sync_.logger().Debug("Synchronizing segments new to the feature flags: " + list);
        Synchronize(std::move(fresh));
    }

private:
    // Fetches pages of one segment until it is current. Returns the change number reached.
    std::int64_t FetchUntil(const std::string& name, const FetchOptions& options, std::optional<std::int64_t> till) {
        while (true) {
            const std::int64_t cn = sync_.storage().snapshot()->SegmentChangeNumber(name).value_or(-1);
            if (till && *till < cn) return cn;
            SegmentChanges changes;
            try {
                changes = api_.Fetch(name, cn, options);
            } catch (const ApiError& e) {
                // Destroy() cut the request short: there is nothing to report.
                if (!sync_.stop().StopRequested()) {
                    sync_.logger().Error("Fetching segment " + name + " failed (" + e.what() + ").");
                }
                throw;
            }
            bool changed = false;
            const std::size_t added = changes.added.size();
            const std::size_t removed = changes.removed.size();
            if (cn == -1) {
                changed = !changes.added.empty();
                sync_.storage().PutSegment(name, std::move(changes.added), changes.till);
            } else {
                changed = sync_.storage().UpdateSegment(name, changes.added, changes.removed, changes.till);
            }
            // Counts only: segment members are customer keys.
            if (changed) {
                sync_.logger().Debug("Segment " + name + " updated to change number " + std::to_string(changes.till) +
                                     ": " + std::to_string(added) + " added, " + std::to_string(removed) + " removed.");
            }
            if (changed) sync_.Emit(InternalEvent::kSegmentsUpdated, {name});
            if (changes.till == changes.since || sync_.stop().StopRequested()) return changes.till;
        }
    }

    // Retries with backoff until the segment reaches `till`. Returns (reached, change number).
    std::pair<bool, std::int64_t> Attempt(const std::string& name, const FetchOptions& options,
                                          std::optional<std::int64_t> till, unsigned& remaining) {
        const SyncTimings& timings = sync_.timings();
        Backoff backoff(timings.on_demand_base, timings.segments_on_demand_max);
        remaining = timings.on_demand_retries;
        while (true) {
            if (remaining > 0) --remaining;
            const std::int64_t cn = FetchUntil(name, options, till);
            if (!till || *till <= cn) return {true, cn};
            if (remaining == 0 || sync_.stop().WaitFor(backoff.NextWait())) return {false, cn};
        }
    }

    SyncContext& sync_;
    SegmentsApi api_;
};

}  // namespace

std::unique_ptr<SegmentFeed> MakeSegmentDefinitions(SyncContext& sync, SegmentsApi api) {
    return std::make_unique<SegmentDefinitions>(sync, std::move(api));
}

}  // namespace split::runtime
