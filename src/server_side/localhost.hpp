#ifndef SPLIT_SERVER_SIDE_LOCALHOST_HPP_
#define SPLIT_SERVER_SIDE_LOCALHOST_HPP_

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>

#include "runtime/local_backend.hpp"
#include "runtime/status.hpp"
#include "runtime/storage.hpp"
#include "runtime/sync.hpp"
#include "server_side/localhost_file.hpp"

namespace split::runtime {

// Localhost mode, ported from `localhost/mod.rs` and `loader.rs` (Python
// `LocalSplitSynchronizer`, `LocalSegmentSynchronizer`, `LocalhostSynchronizer`). Definitions
// come from a file; nothing is sent anywhere.
//
// JSON files load on a background thread that retries with backoff, then refresh periodically
// when `refresh_enabled`. YAML and legacy `.split` files load once on the caller's thread and
// are not refreshed, as in Python.

struct LocalhostConfig {
    std::string split_file;
    // Segment files are `<directory>/<segment name>.json`.
    std::string segment_directory;
    bool refresh_enabled = false;
    Millis features_refresh_rate{30'000};
    Millis segments_refresh_rate{30'000};
    std::vector<std::string> flag_sets_filter;
};

class Localhost {
public:
    using ReadyCallback = std::function<void()>;

    Localhost(LocalhostConfig config, EventSink sink, Logger logger, SyncTimings timings = {});
    ~Localhost();
    Localhost(const Localhost&) = delete;
    Localhost& operator=(const Localhost&) = delete;

    void OnReady(ReadyCallback callback);

    const std::shared_ptr<InMemoryStorage>& storage() const noexcept { return storage_; }
    std::shared_ptr<const Snapshot> snapshot() const { return storage_->snapshot(); }
    bool IsReady() const { return health_->IsReady(); }
    bool BlockUntilReady(Millis timeout) const { return health_->WaitReady(timeout); }
    Status status() const { return health_->status(); }

    // Loads the definitions. A YAML or legacy file that cannot be read throws LocalhostError.
    // Idempotent.
    void Start();

    // One refresh tick on the calling thread: JSON definitions, then every referenced segment.
    void Refresh();

    // Stops the background thread and waits for it. Called from the ready callback, which runs on that
    // thread, it only requests the stop; the next `stop` from another thread, or the destructor, joins.
    void stop();

private:
    std::string ReadFlags() const;
    void LoadStatic();
    NameSet LoadJson();
    bool LoadSegment(const std::string& name);
    bool LoadSegments(std::optional<NameSet> names);
    // Throws LocalhostError.
    void Synchronize();
    void MarkReady();
    void Run();
    void RunLoop();
    // The first load, retried with backoff; marks the SDK ready afterwards. False when a stop cut it short.
    bool LoadInitially();
    void Emit(InternalEvent event, const NameSet& names) const;

    LocalhostConfig config_;
    EventSink sink_;
    Logger logger_;
    SyncTimings timings_;
    core::FlagFormat format_;
    std::shared_ptr<InMemoryStorage> storage_;
    std::shared_ptr<Health> health_;
    StopSignal stop_;

    std::mutex mutex_;
    ReadyCallback ready_callback_;
    bool started_ = false;
    std::thread thread_;
    // Set by the worker thread when it starts; lets `stop` recognise a call made from that thread.
    std::atomic<std::thread::id> worker_id_{};

    // Last content applied, so unchanged files are skipped (Python compares digests).
    // Default seed for flags that have none. Fixed per instance so an unchanged file keeps the same content.
    const std::int64_t default_seed_ = NowMs() / 1000;
    std::mutex applied_mutex_;
    std::optional<std::string> applied_definitions_;
    std::map<std::string, std::string> applied_segments_;
};

}  // namespace split::runtime

#endif
