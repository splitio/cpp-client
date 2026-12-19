#include "client_side/memberships.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <system_error>
#include <thread>
#include <vector>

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
                // The key itself is customer data and is not logged.
                sync_.logger().Error(std::string("Fetching the segment memberships of a key failed (") + e.what() +
                                     "); the next poll or streaming update tries again.");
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
            if (!changed.empty() && sync_.logger().Enabled(LogLevel::kDebug)) {
                std::string list;
                for (const auto& name : changed) list += (list.empty() ? "" : ", ") + name;
                sync_.logger().Debug(std::string("Segment memberships of a key ") + (loaded_ ? "updated" : "loaded") +
                                     ": " + std::to_string(changed.size()) + " segments changed: " + list + ".");
            }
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
// needs; each key added later is loaded in the background until it succeeds, so asking for a client never
// blocks the caller and a key that cannot be fetched does not hold the others back. The loads share a small
// pool of threads (kMaxLoaders): there is no limit on the number of keys, so there must be one on the threads.
// A failed load waits for its own backoff without holding a thread, and the threads end when nothing is left.
class ClientMemberships final : public SegmentFeed {
public:
    ClientMemberships(SyncContext& sync, std::shared_ptr<MembershipsApi> api, std::shared_ptr<KeyRegistry> keys)
        : sync_(sync), api_(std::move(api)), keys_(std::move(keys)) {
        feeds_[keys_->bootstrap_key()] = Make(keys_->bootstrap_key(), true);
    }

    ~ClientMemberships() override { Stop(); }

    void SynchronizeInitial() override {
        // The first key's client can be destroyed before this runs, which retires its feed. Its memberships are
        // then not needed, and the flags alone make the initial synchronization.
        const auto first = Find(keys_->bootstrap_key());
        if (first && !first->Synchronize(std::nullopt, false) && !first->retired()) {
            throw SyncError(SyncError::Kind::kApi, "memberships sync failed");
        }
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
        ReapFinishedLoaders();
        auto feed = Make(key, false);
        feeds_[key] = feed;
        pending_.push_back({feed, Backoff(Millis(1'000), Millis(60'000), true), std::chrono::steady_clock::now()});
        if (active_loaders_ < kMaxLoaders) {
            auto done = std::make_shared<std::atomic<bool>>(false);
            try {
                loaders_.push_back({StartThread([this, done] {
                                        Load();
                                        done->store(true);
                                    }),
                                    done});
                ++active_loaders_;
            } catch (const std::system_error&) {
                if (active_loaders_ == 0) {
                    // Nothing will ever fetch this key: forget it, so a later AddKey can try again and the caller
                    // (which removes the events scope it added) is not left with a key that is served but never
                    // loads. Retire, not Remove: it also undoes the first key coming back.
                    pending_.pop_back();
                    feeds_.erase(key);
                    keys_->Retire(key);
                    sync_.logger().Error("Could not start the thread that loads the memberships of a new key.");
                    return false;
                }
                // The running loaders take this key too.
            }
        }
        loader_cv_.notify_one();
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
        std::vector<Loader> loaders;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopped_ = true;
            pending_.clear();
            loaders.swap(loaders_);
        }
        loader_cv_.notify_all();
        for (auto& loader : loaders) {
            if (loader.thread.joinable()) loader.thread.join();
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

    // The key's feed, or null when the key is not served (it was retired or removed).
    std::shared_ptr<KeyMemberships> Find(const std::string& key) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = feeds_.find(key);
        return it == feeds_.end() ? nullptr : it->second;
    }

    // Joins the loaders that already ended, so adding and removing keys does not pile up threads.
    // Caller holds `mutex_`.
    void ReapFinishedLoaders() {
        for (auto it = loaders_.begin(); it != loaders_.end();) {
            if (it->done->load()) {
                it->thread.join();
                it = loaders_.erase(it);
            } else {
                ++it;
            }
        }
    }

    // A loader thread: loads the pending keys, the one due first each time, until none is left or the SDK stops.
    // A failed key goes back to the list with the next wait of its own backoff. A key that was removed is dropped.
    void Load() {
        const std::size_t running = ++MembershipLoadersRunning();
        std::size_t peak = MembershipLoadersPeak().load();
        while (running > peak && !MembershipLoadersPeak().compare_exchange_weak(peak, running)) {
        }
        std::unique_lock<std::mutex> lock(mutex_);
        while (!stopped_ && !sync_.stop().StopRequested()) {
            pending_.erase(std::remove_if(pending_.begin(), pending_.end(),
                                          [](const PendingLoad& p) { return p.feed->retired(); }),
                           pending_.end());
            if (pending_.empty()) break;
            const auto next =
                std::min_element(pending_.begin(), pending_.end(),
                                 [](const PendingLoad& a, const PendingLoad& b) { return a.due < b.due; });
            const auto now = std::chrono::steady_clock::now();
            if (next->due > now) {
                // Woken by a new key or Stop(); the cap lets a stop request without Stop() be seen soon.
                // A copy, not std::min's reference into pending_: wait_until reads the deadline while the lock
                // is released, and other threads change pending_ then.
                const std::chrono::steady_clock::time_point deadline = std::min(next->due, now + kLoaderPollCap);
                loader_cv_.wait_until(lock, deadline);
                continue;
            }
            PendingLoad load = std::move(*next);
            pending_.erase(next);
            lock.unlock();
            const bool loaded = load.feed->Synchronize(std::nullopt, false);
            lock.lock();
            if (!loaded && !load.feed->retired() && !stopped_) {
                load.due = std::chrono::steady_clock::now() + load.backoff.NextWait();
                pending_.push_back(std::move(load));
            }
        }
        --active_loaders_;
        lock.unlock();
        --MembershipLoadersRunning();
    }

    // Loader threads at most. Each holds one blocking request at a time.
    static constexpr std::size_t kMaxLoaders = 4;
    static constexpr std::chrono::milliseconds kLoaderPollCap{1'000};

    SyncContext& sync_;
    std::shared_ptr<MembershipsApi> api_;
    std::shared_ptr<KeyRegistry> keys_;
    mutable std::mutex mutex_;
    std::map<std::string, std::shared_ptr<KeyMemberships>> feeds_;
    struct Loader {
        std::thread thread;
        std::shared_ptr<std::atomic<bool>> done;
    };
    std::vector<Loader> loaders_;
    std::size_t active_loaders_ = 0;
    struct PendingLoad {
        std::shared_ptr<KeyMemberships> feed;
        Backoff backoff;
        std::chrono::steady_clock::time_point due;
    };
    // Keys waiting for their first load; a load under way is not listed.
    std::vector<PendingLoad> pending_;
    std::condition_variable loader_cv_;
    std::function<void(const std::string&)> on_loaded_;
    bool stopped_ = false;
};

}  // namespace

std::unique_ptr<SegmentFeed> MakeClientMemberships(SyncContext& sync, std::shared_ptr<MembershipsApi> api,
                                                   std::shared_ptr<KeyRegistry> keys) {
    return std::make_unique<ClientMemberships>(sync, std::move(api), std::move(keys));
}

}  // namespace split::runtime
