#include "client_side/memberships.hpp"

#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <system_error>
#include <thread>

#include "runtime/sync.hpp"
#include "runtime/test_hooks.hpp"
#include "runtime/thread_start.hpp"

namespace split::runtime {

namespace {

// Client-side. Keeps the segments one key belongs to; segment definitions are never fetched.
class KeyMemberships final : public MembershipFeed {
public:
    // `persist` mirrors the memberships into the persistent cache, which is kept for one identity only.
    // `on_loaded` is called, outside any lock, the first time a fetch succeeds.
    KeyMemberships(SyncContext& sync, std::shared_ptr<MembershipsApi> api, std::string key, bool persist,
                   std::function<void(const std::string&)> on_loaded)
        : sync_(sync),
          api_(std::move(api)),
          key_(std::move(key)),
          persist_(persist),
          on_loaded_(std::move(on_loaded)) {}

    const std::string& key() const override { return key_; }

    bool Synchronize(std::optional<std::int64_t> till, bool revalidate) override { return Fetch(till, revalidate); }

    bool ApplyDelta(bool large, const std::vector<std::string>& added, const std::vector<std::string>& removed,
                    std::int64_t change_number) override {
        NameSet changed;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const auto snapshot = sync_.storage().snapshot();
            if (retired_.load() || !snapshot->MembershipsLoaded(key_)) return false;
            MembershipState next = snapshot->memberships(key_);
            auto& names = large ? next.large_segments : next.segments;
            auto& cn = large ? next.large_segments_change_number : next.segments_change_number;
            if (cn && change_number <= *cn) return false;
            for (const auto& name : added) names.insert(name);
            for (const auto& name : removed) names.erase(name);
            cn = change_number;
            if (!StoreIfLive(std::move(next), changed)) return false;
        }
        Finish(changed);
        return true;
    }

    std::optional<std::int64_t> ChangeNumber(bool large) const override {
        const auto snapshot = sync_.storage().snapshot();
        if (!snapshot->MembershipsLoaded(key_)) return std::nullopt;
        return large ? snapshot->memberships(key_).large_segments_change_number
                     : snapshot->memberships(key_).segments_change_number;
    }

    // After this the feed stores nothing more: a fetch already under way ends without writing.
    // Waits only for a store that is under way, so the caller can remove the stored memberships afterwards.
    void Retire() {
        std::lock_guard<std::mutex> lock(commit_mutex_);
        retired_.store(true);
    }
    bool retired() const noexcept { return retired_.load(); }

private:
    bool Fetch(std::optional<std::int64_t> till, bool revalidate) {
        NameSet changed;
        bool first = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (sync_.stop().StopRequested() || retired_.load()) return false;
            Memberships fetched;
            try {
                FetchOptions options;
                options.cache_control = revalidate;
                options.till = till;
                fetched = api_->Fetch(key_, options);
            } catch (const ApiError& e) {
                // Destroy() or a removed key cut the request short: that is not a failure to report.
                if (sync_.stop().StopRequested() || retired_.load()) return false;
                sync_.logger().Error("Exception raised while fetching memberships");
                sync_.logger().Debug(std::string("Exception information: ") + e.what());
                return false;
            }
            // The key was removed while the request was out: nothing of it is kept.
            if (retired_.load()) return false;
            MembershipState next;
            next.segments.insert(fetched.segments.begin(), fetched.segments.end());
            next.large_segments.insert(fetched.large_segments.begin(), fetched.large_segments.end());
            next.segments_change_number = fetched.segments_change_number;
            next.large_segments_change_number = fetched.large_segments_change_number;
            MembershipsBeforeStoreHook::Run(key_);
            if (!StoreIfLive(std::move(next), changed)) return false;
            sync_.health().RecordSuccess(Resource::kSegments);
            first = !loaded_;
            loaded_ = true;
        }
        Finish(changed);
        MembershipsStoredHook::Run(key_);
        if (first && on_loaded_) on_loaded_(key_);
        return true;
    }

    // Stores unless the feed was retired, and does so atomically with Retire: a store that has begun is finished
    // before Retire returns, and none begins afterwards, so removing the key's memberships after Retire is final.
    bool StoreIfLive(MembershipState next, NameSet& changed) {
        std::lock_guard<std::mutex> lock(commit_mutex_);
        if (retired_.load()) return false;
        Store(std::move(next), changed);
        return true;
    }

    // Mirrors `next` into the persistent cache and replaces the stored memberships. Caller holds `mutex_`.
    void Store(MembershipState next, NameSet& changed) {
        if (persist_) {
            if (const auto& cache = sync_.cache()) cache->RecordMemberships(next);
        }
        changed = sync_.storage().ReplaceMemberships(key_, std::move(next));
    }

    // Outside the lock: saves the cache and tells listeners which segments changed.
    void Finish(const NameSet& changed) {
        if (persist_) {
            if (const auto& cache = sync_.cache()) cache->SaveIfDue(false, NowMs());
        }
        if (!changed.empty()) sync_.EmitKeySegments(key_, changed);
    }

    SyncContext& sync_;
    std::shared_ptr<MembershipsApi> api_;
    const std::string key_;
    const bool persist_;
    const std::function<void(const std::string&)> on_loaded_;
    std::atomic<bool> retired_{false};
    // Serializes the stores with Retire. Never held while waiting for the network.
    std::mutex commit_mutex_;
    // Keeps a fetch and its application together.
    std::mutex mutex_;
    bool loaded_ = false;
};

// Client-side. One KeyMemberships per served key. The first key is the one the initial synchronization
// needs; each key added later is fetched on a thread of its own until it succeeds, so asking for a client
// never blocks the caller and a key that cannot be fetched does not hold the others back.
class ClientMemberships final : public SegmentFeed {
public:
    ClientMemberships(SyncContext& sync, std::shared_ptr<MembershipsApi> api, std::shared_ptr<KeyRegistry> keys)
        : sync_(sync), api_(std::move(api)), keys_(std::move(keys)) {
        feeds_[keys_->bootstrap_key()] = Make(keys_->bootstrap_key(), true);
    }

    ~ClientMemberships() override { Stop(); }

    void SynchronizeInitial() override {
        const auto first = Find(keys_->bootstrap_key());
        if (!first->Synchronize(std::nullopt, false)) throw SyncError(SyncError::Kind::kApi, "memberships sync failed");
        for (const auto& feed : membership_feeds()) {
            if (feed->key() != keys_->bootstrap_key()) feed->Synchronize(std::nullopt, false);
        }
    }

    bool Synchronize(std::optional<NameSet>) override {
        bool all = true;
        for (const auto& feed : membership_feeds()) all = feed->Synchronize(std::nullopt, false) && all;
        return all;
    }

    bool SynchronizeOne(const std::string&, std::optional<std::int64_t>) override { return false; }

    // The memberships list every segment of the key, so new flags need no extra fetch.
    void SynchronizeNew(NameSet) override {}

    std::vector<std::shared_ptr<MembershipFeed>> membership_feeds() override {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<std::shared_ptr<MembershipFeed>> out;
        out.reserve(feeds_.size());
        for (const auto& entry : feeds_) out.push_back(entry.second);
        return out;
    }

    bool AddKey(const std::string& key) override {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopped_ || !keys_->Add(key)) return false;
        ReapFinishedStarters();
        auto feed = Make(key, false);
        feeds_[key] = feed;
        auto done = std::make_shared<std::atomic<bool>>(false);
        try {
            starters_.push_back({StartThread([this, feed, done] {
                                     Start(feed);
                                     done->store(true);
                                 }),
                                 done});
        } catch (const std::system_error&) {
            // Nothing will ever fetch this key: forget it, so a later AddKey can try again and the caller
            // (which removes the events scope it added) is not left with a key that is served but never loads.
            feeds_.erase(key);
            keys_->Remove(key);
            sync_.logger().Error("Could not start the thread that loads the memberships of a new key.");
            return false;
        }
        return true;
    }

    bool RemoveKey(const std::string& key) override {
        std::shared_ptr<KeyMemberships> feed;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!keys_->Remove(key)) return false;
            const auto it = feeds_.find(key);
            if (it == feeds_.end()) return false;
            feed = std::move(it->second);
            feeds_.erase(it);
        }
        feed->Retire();
        sync_.storage().RemoveMemberships(key);
        return true;
    }

    bool RetireKey(const std::string& key) override {
        std::shared_ptr<KeyMemberships> feed;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!keys_->Retire(key)) return false;
            const auto it = feeds_.find(key);
            if (it == feeds_.end()) return false;
            feed = std::move(it->second);
            feeds_.erase(it);
        }
        feed->Retire();
        sync_.storage().RemoveMemberships(key);
        return true;
    }

    void OnMembershipsLoaded(std::function<void(const std::string&)> callback) override {
        std::lock_guard<std::mutex> lock(mutex_);
        on_loaded_ = std::move(callback);
    }

    std::uint64_t keys_version() const override { return keys_->version(); }

    void Stop() override {
        std::vector<Starter> starters;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopped_ = true;
            starters.swap(starters_);
        }
        for (auto& starter : starters) {
            if (starter.thread.joinable()) starter.thread.join();
        }
    }

private:
    std::shared_ptr<KeyMemberships> Make(const std::string& key, bool persist) {
        return std::make_shared<KeyMemberships>(sync_, api_, key, persist, [this](const std::string& loaded) {
            std::function<void(const std::string&)> callback;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                callback = on_loaded_;
            }
            if (callback) callback(loaded);
        });
    }

    std::shared_ptr<KeyMemberships> Find(const std::string& key) {
        std::lock_guard<std::mutex> lock(mutex_);
        return feeds_.at(key);
    }

    // Joins the starters that already ended, so adding and removing keys does not pile up threads.
    // Caller holds `mutex_`.
    void ReapFinishedStarters() {
        for (auto it = starters_.begin(); it != starters_.end();) {
            if (it->done->load()) {
                it->thread.join();
                it = starters_.erase(it);
            } else {
                ++it;
            }
        }
    }

    // Fetches until it works, the key is removed or the SDK stops.
    void Start(const std::shared_ptr<KeyMemberships>& feed) {
        Backoff backoff(Millis(1'000), Millis(60'000), true);
        while (!feed->retired() && !sync_.stop().StopRequested()) {
            if (feed->Synchronize(std::nullopt, false)) return;
            if (sync_.stop().WaitFor(backoff.NextWait())) return;
        }
    }

    SyncContext& sync_;
    std::shared_ptr<MembershipsApi> api_;
    std::shared_ptr<KeyRegistry> keys_;
    mutable std::mutex mutex_;
    std::map<std::string, std::shared_ptr<KeyMemberships>> feeds_;
    struct Starter {
        std::thread thread;
        std::shared_ptr<std::atomic<bool>> done;
    };
    std::vector<Starter> starters_;
    std::function<void(const std::string&)> on_loaded_;
    bool stopped_ = false;
};

}  // namespace

std::unique_ptr<SegmentFeed> MakeClientMemberships(SyncContext& sync, std::shared_ptr<MembershipsApi> api,
                                                   std::shared_ptr<KeyRegistry> keys) {
    return std::make_unique<ClientMemberships>(sync, std::move(api), std::move(keys));
}

}  // namespace split::runtime
