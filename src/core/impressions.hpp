#ifndef SPLIT_CORE_IMPRESSIONS_HPP_
#define SPLIT_CORE_IMPRESSIONS_HPP_

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "core/client.hpp"

namespace split::core {

// Impression hashing, dedupe and counting, ported from `impressions.rs`. Callers pass the current
// time; nothing here reads a clock.

inline constexpr std::int64_t kHourMs = 3'600'000;
inline constexpr std::size_t kObserverCacheSize = 500'000;
// Client-side SDKs keep only the latest 500 impression hashes (`LAST_SEEN_CACHE_SIZE`).
inline constexpr std::size_t kDeviceObserverCacheSize = 500;

// Truncates a millisecond timestamp to the start of its hour.
std::int64_t TruncateTime(std::int64_t timestamp_ms) noexcept;

// `key:feature:treatment:label:changeNumber`, the string hashed for dedupe. An empty or missing
// field becomes "UNKNOWN"; a missing change number becomes 0.
std::string HashInput(const Impression& impression);

// Dedupe hash: murmur3 x64-128, seed 0, first 64 bits.
std::uint64_t ImpressionHash(const Impression& impression);

// Bounded test-and-set LRU cache from hash to impression time.
class LruCache {
public:
    explicit LruCache(std::size_t max_size);

    // Stores `value` for `key`, marks it most recently used and returns the previous value.
    std::optional<std::int64_t> TestAndSet(std::uint64_t key, std::int64_t value);

    std::size_t Size() const noexcept { return entries_.size(); }
    void Clear();

private:
    std::size_t max_size_;
    std::uint64_t tick_ = 0;
    // key -> (value, tick)
    std::unordered_map<std::uint64_t, std::pair<std::int64_t, std::uint64_t>> entries_;
    // tick -> key, so the oldest entry is first.
    std::map<std::uint64_t, std::uint64_t> order_;
};

// Sets `previous_time` on impressions that were seen before. Keeps the latest time seen.
class Observer {
public:
    explicit Observer(std::size_t size);

    void TestAndSet(Impression& impression);

private:
    LruCache cache_;
};

struct CountPerFeature {
    std::string feature;
    std::int64_t time_frame = 0;
    std::int64_t count = 0;
};

// Counts impressions per feature and hour.
class Counter {
public:
    void Track(const std::vector<Impression>& impressions, std::int64_t inc);
    // Empties the counter. Order is not defined; callers that compare sort the result.
    std::vector<CountPerFeature> PopAll();
    // Merges counts back, adding no new feature and hour once `limit` entries are held. Returns
    // the counts dropped.
    std::size_t Restore(const std::vector<CountPerFeature>& counts, std::size_t limit = SIZE_MAX);
    std::size_t Size() const noexcept { return data_.size(); }

private:
    std::map<std::pair<std::string, std::int64_t>, std::int64_t> data_;
};

enum class ImpressionsMode { kOptimized, kDebug, kNone };

// Parses the configuration value (case-insensitive); unknown values mean Optimized.
ImpressionsMode ParseImpressionsMode(std::string_view raw);

// What a strategy decides to send, show the listener, count, and feed to the unique-keys tracker.
struct ProcessedImpressions {
    std::vector<Impression> to_log;
    std::vector<Impression> for_listener;
    std::vector<Impression> to_count;
    std::vector<std::pair<std::string, std::string>> unique_keys;
};

// One impressions mode. Optimized dedupes within the current hour; Debug logs everything;
// None logs nothing and records unique keys instead.
class Strategy {
public:
    explicit Strategy(ImpressionsMode mode, std::size_t observer_size = kObserverCacheSize);

    ImpressionsMode mode() const noexcept { return mode_; }

    ProcessedImpressions Process(std::vector<Impression> impressions, std::int64_t now_ms);

private:
    ImpressionsMode mode_;
    std::optional<Observer> observer_;
};

inline constexpr std::size_t kUniqueKeysCacheSize = 30'000;

// Bloom filter sized for `max_elements` at the given false-positive rate.
class BloomFilter {
public:
    BloomFilter(std::size_t max_elements, double error_rate);
    void Add(std::string_view data);
    bool Contains(std::string_view data) const;
    void Clear();

private:
    template <typename F>
    void ForEachPosition(std::string_view data, F&& f) const;

    std::vector<std::uint64_t> bits_;
    std::uint64_t num_bits_ = 0;
    std::uint32_t num_hashes_ = 0;
};

// Tracks the distinct keys evaluated per feature (the None mode and disabled flags).
class UniqueKeysTracker {
public:
    using Keys = std::unordered_map<std::string, std::unordered_set<std::string>>;

    explicit UniqueKeysTracker(std::size_t cache_size);
    // Records `key` for `feature`. Returns false when the pair was already seen.
    bool Track(const std::string& key, const std::string& feature);
    // True when more keys than the cache size are waiting; the caller should flush.
    bool IsFull() const noexcept { return current_size_ > cache_size_; }
    void ClearFilter() { filter_.Clear(); }
    // Returns the keys and how many there were.
    std::pair<Keys, std::size_t> PopAll();
    // Puts popped keys back, e.g. after a failed post. The filter already holds them. Stops once
    // `limit` keys are held and returns how many were dropped.
    std::size_t Restore(const std::string& feature, const std::vector<std::string>& keys, std::size_t limit = SIZE_MAX);
    std::size_t Size() const noexcept { return current_size_; }

private:
    std::size_t cache_size_;
    BloomFilter filter_;
    Keys cache_;
    std::size_t current_size_ = 0;
};

// Routes each impression to the configured strategy, or to the None strategy when its flag has
// impressions disabled (Python `engine/impressions/impressions.py::Manager`).
class ImpressionsManager {
public:
    explicit ImpressionsManager(ImpressionsMode mode, std::size_t observer_size = kObserverCacheSize);
    ImpressionsMode Mode() const noexcept { return strategy_.mode(); }
    // Processes (impression, impressions_disabled) pairs. Also returns how many were deduped.
    std::pair<ProcessedImpressions, std::size_t> Process(std::vector<std::pair<Impression, bool>> impressions,
                                                         std::int64_t now_ms);

private:
    Strategy strategy_;
    Strategy none_strategy_;
};

}  // namespace split::core

#endif
