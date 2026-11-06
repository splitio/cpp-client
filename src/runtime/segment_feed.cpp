#include "runtime/segment_feed.hpp"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>

#include "runtime/sync.hpp"

namespace split::runtime {

namespace {

// Server-side. Downloads the members of every segment the stored flags reference.
class SegmentDefinitions final : public SegmentFeed {
public:
    SegmentDefinitions(SyncContext& sync, SegmentsApi api) : sync_(sync), api_(std::move(api)) {}

    void SynchronizeInitial() override {
        if (!Synchronize(std::nullopt)) sync_.logger().Warning("Segments failed to synchronize.");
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
                } catch (const std::exception&) {
                    ok = false;
                }
                if (!ok) all_ok = false;
            }
        };
        const std::size_t threads = std::min(kMaxSegmentWorkers, work.size());
        std::vector<std::thread> pool;
        pool.reserve(threads > 0 ? threads - 1 : 0);
        for (std::size_t t = 1; t < threads; ++t) pool.emplace_back(worker);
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
            sync_.logger().Debug("No changes fetched after " +
                                 std::to_string(sync_.timings().on_demand_retries - remaining) +
                                 " attempts with CDN bypassed.");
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
        for (const auto& name : fresh) list += (list.empty() ? "" : ",") + name;
        sync_.logger().Debug("Synching Segments: " + list);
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
                sync_.logger().Error("Exception raised while fetching segment " + name);
                sync_.logger().Debug(std::string("Exception information: ") + e.what());
                throw;
            }
            bool changed = false;
            if (cn == -1) {
                changed = !changes.added.empty();
                sync_.storage().PutSegment(name, std::move(changes.added), changes.till);
            } else {
                changed = sync_.storage().UpdateSegment(name, changes.added, changes.removed, changes.till);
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

// Client-side. Downloads the segments one key belongs to; segment definitions are never fetched.
class DeviceMemberships final : public SegmentFeed, public MembershipFeed {
public:
    DeviceMemberships(SyncContext& sync, std::shared_ptr<MembershipsApi> api, std::string key)
        : sync_(sync), api_(std::move(api)), key_(std::move(key)) {}

    // SegmentFeed ---------------------------------------------------------------------------

    void SynchronizeInitial() override {
        if (!Fetch(std::nullopt, false)) throw SyncError(SyncError::Kind::kApi, "memberships sync failed");
    }

    bool Synchronize(std::optional<NameSet>) override { return Fetch(std::nullopt, false); }

    bool SynchronizeOne(const std::string&, std::optional<std::int64_t>) override { return false; }

    // The memberships list every segment of the key, so new flags need no extra fetch.
    void SynchronizeNew(NameSet) override {}

    MembershipFeed* memberships() noexcept override { return this; }

    // MembershipFeed ------------------------------------------------------------------------

    const std::string& key() const override { return key_; }

    bool Synchronize(std::optional<std::int64_t> till, bool revalidate) override { return Fetch(till, revalidate); }

    bool ApplyDelta(bool large, const std::vector<std::string>& added, const std::vector<std::string>& removed,
                    std::int64_t change_number) override {
        NameSet changed;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const auto snapshot = sync_.storage().snapshot();
            if (!snapshot->MembershipsLoaded()) return false;
            MembershipState next = snapshot->memberships();
            auto& names = large ? next.large_segments : next.segments;
            auto& cn = large ? next.large_segments_change_number : next.segments_change_number;
            if (cn && change_number <= *cn) return false;
            for (const auto& name : added) names.insert(name);
            for (const auto& name : removed) names.erase(name);
            cn = change_number;
            Store(std::move(next), changed);
        }
        Finish(changed);
        return true;
    }

    std::optional<std::int64_t> ChangeNumber(bool large) const override {
        const auto snapshot = sync_.storage().snapshot();
        if (!snapshot->MembershipsLoaded()) return std::nullopt;
        return large ? snapshot->memberships().large_segments_change_number
                     : snapshot->memberships().segments_change_number;
    }

private:
    bool Fetch(std::optional<std::int64_t> till, bool revalidate) {
        NameSet changed;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (sync_.stop().StopRequested()) return false;
            Memberships fetched;
            try {
                FetchOptions options;
                options.cache_control = revalidate;
                options.till = till;
                fetched = api_->Fetch(key_, options);
            } catch (const ApiError& e) {
                sync_.logger().Error("Exception raised while fetching memberships");
                sync_.logger().Debug(std::string("Exception information: ") + e.what());
                return false;
            }
            MembershipState next;
            next.segments.insert(fetched.segments.begin(), fetched.segments.end());
            next.large_segments.insert(fetched.large_segments.begin(), fetched.large_segments.end());
            next.segments_change_number = fetched.segments_change_number;
            next.large_segments_change_number = fetched.large_segments_change_number;
            Store(std::move(next), changed);
            sync_.health().RecordSuccess(Resource::kSegments);
        }
        Finish(changed);
        return true;
    }

    // Mirrors `next` into the persistent cache and replaces the stored memberships. Caller holds `mutex_`.
    void Store(MembershipState next, NameSet& changed) {
        if (const auto& cache = sync_.cache()) cache->RecordMemberships(next);
        changed = sync_.storage().ReplaceMemberships(std::move(next));
    }

    // Outside the lock: saves the cache and tells listeners which segments changed.
    void Finish(const NameSet& changed) {
        if (const auto& cache = sync_.cache()) cache->SaveIfDue(false, NowMs());
        if (!changed.empty()) sync_.Emit(InternalEvent::kSegmentsUpdated, changed);
    }

    SyncContext& sync_;
    std::shared_ptr<MembershipsApi> api_;
    const std::string key_;
    // Keeps a fetch and its application together.
    std::mutex mutex_;
};

}  // namespace

std::unique_ptr<SegmentFeed> MakeSegmentDefinitions(SyncContext& sync, SegmentsApi api) {
    return std::make_unique<SegmentDefinitions>(sync, std::move(api));
}

std::unique_ptr<SegmentFeed> MakeDeviceMemberships(SyncContext& sync, std::shared_ptr<MembershipsApi> api,
                                                   std::string key) {
    return std::make_unique<DeviceMemberships>(sync, std::move(api), std::move(key));
}

}  // namespace split::runtime
