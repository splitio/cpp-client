#include "core/impressions.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/hash.hpp"

namespace split::core {
namespace {

const char* OrUnknown(const std::string& value) { return value.empty() ? "UNKNOWN" : value.c_str(); }

const char* OrUnknown(const std::optional<std::string>& value) {
    return !value || value->empty() ? "UNKNOWN" : value->c_str();
}

}  // namespace

std::int64_t TruncateTime(std::int64_t timestamp_ms) noexcept {
    const std::int64_t remainder = timestamp_ms % kHourMs;
    // rem_euclid: a negative remainder wraps forward, so the result stays at or before the input.
    return remainder < 0 ? timestamp_ms - (remainder + kHourMs) : timestamp_ms - remainder;
}

std::string HashInput(const Impression& impression) {
    std::string out;
    out.reserve(64);
    out += OrUnknown(impression.key_name);
    out += ':';
    out += OrUnknown(impression.feature);
    out += ':';
    out += OrUnknown(impression.treatment);
    out += ':';
    out += OrUnknown(impression.label);
    out += ':';
    out += std::to_string(impression.change_number.value_or(0));
    return out;
}

std::uint64_t ImpressionHash(const Impression& impression) { return Murmur3128X64(HashInput(impression), 0); }

LruCache::LruCache(std::size_t max_size) : max_size_(std::max<std::size_t>(max_size, 1)) {}

std::optional<std::int64_t> LruCache::TestAndSet(std::uint64_t key, std::int64_t value) {
    ++tick_;
    std::optional<std::int64_t> previous;
    const auto found = entries_.find(key);
    if (found != entries_.end()) {
        order_.erase(found->second.second);
        previous = found->second.first;
        found->second = {value, tick_};
    } else {
        entries_.emplace(key, std::pair<std::int64_t, std::uint64_t>{value, tick_});
    }
    order_.emplace(tick_, key);
    if (entries_.size() > max_size_ && !order_.empty()) {
        const auto oldest = order_.begin();
        entries_.erase(oldest->second);
        order_.erase(oldest);
    }
    return previous;
}

void LruCache::Clear() {
    entries_.clear();
    order_.clear();
}

Observer::Observer(std::size_t size) : cache_(size) {}

void Observer::TestAndSet(Impression& impression) {
    impression.previous_time = cache_.TestAndSet(ImpressionHash(impression), impression.time);
}

void Counter::Track(const std::vector<Impression>& impressions, std::int64_t inc) {
    for (const Impression& impression : impressions) {
        data_[{impression.feature, TruncateTime(impression.time)}] += inc;
    }
}

std::vector<CountPerFeature> Counter::PopAll() {
    std::vector<CountPerFeature> out;
    out.reserve(data_.size());
    for (auto& [key, count] : data_) {
        out.push_back(CountPerFeature{key.first, key.second, count});
    }
    data_.clear();
    return out;
}

std::size_t Counter::Restore(const std::vector<CountPerFeature>& counts, std::size_t limit) {
    std::size_t dropped = 0;
    for (const CountPerFeature& count : counts) {
        const std::pair<std::string, std::int64_t> key{count.feature, count.time_frame};
        const auto found = data_.find(key);
        if (found != data_.end()) {
            found->second += count.count;
        } else if (data_.size() < limit) {
            data_.emplace(key, count.count);
        } else {
            ++dropped;
        }
    }
    return dropped;
}

ImpressionsMode ParseImpressionsMode(std::string_view raw) {
    std::string upper(raw);
    std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return std::toupper(c); });
    if (upper == "DEBUG") return ImpressionsMode::kDebug;
    if (upper == "NONE") return ImpressionsMode::kNone;
    return ImpressionsMode::kOptimized;
}

Strategy::Strategy(ImpressionsMode mode, std::size_t observer_size) : mode_(mode) {
    if (mode != ImpressionsMode::kNone) observer_.emplace(observer_size);
}

ProcessedImpressions Strategy::Process(std::vector<Impression> impressions, std::int64_t now_ms) {
    if (!observer_) {
        ProcessedImpressions out;
        out.to_count = impressions;
        out.for_listener = std::move(impressions);
        out.unique_keys.reserve(out.for_listener.size());
        for (const Impression& impression : out.for_listener) {
            out.unique_keys.emplace_back(impression.key_name, impression.feature);
        }
        return out;
    }
    for (Impression& impression : impressions) {
        if (!impression.properties) observer_->TestAndSet(impression);
    }
    ProcessedImpressions out;
    if (mode_ == ImpressionsMode::kDebug) {
        out.to_log = impressions;
        out.for_listener = std::move(impressions);
        return out;
    }
    const std::int64_t this_hour = TruncateTime(now_ms);
    for (const Impression& impression : impressions) {
        if (impression.previous_time) out.to_count.push_back(impression);
        if (!impression.previous_time || *impression.previous_time < this_hour) out.to_log.push_back(impression);
    }
    out.for_listener = std::move(impressions);
    return out;
}

BloomFilter::BloomFilter(std::size_t max_elements, double error_rate) {
    const double n = static_cast<double>(std::max<std::size_t>(max_elements, 1));
    const double ln2 = std::log(2.0);
    num_bits_ = static_cast<std::uint64_t>(std::max(64.0, std::ceil((-n * std::log(error_rate)) / (ln2 * ln2))));
    num_hashes_ = static_cast<std::uint32_t>(std::max(1.0, std::round((static_cast<double>(num_bits_) / n) * ln2)));
    bits_.assign(static_cast<std::size_t>((num_bits_ + 63) / 64), 0);
}

template <typename F>
void BloomFilter::ForEachPosition(std::string_view data, F&& f) const {
    const std::uint64_t h1 = Murmur3128X64(data, 0);
    const std::uint64_t h2 = Murmur3128X64(data, 0x9747b28c) | 1;
    for (std::uint64_t i = 0; i < num_hashes_; ++i) {
        if (!f((h1 + i * h2) % num_bits_)) return;
    }
}

void BloomFilter::Add(std::string_view data) {
    ForEachPosition(data, [&](std::uint64_t p) {
        bits_[static_cast<std::size_t>(p / 64)] |= std::uint64_t{1} << (p % 64);
        return true;
    });
}

bool BloomFilter::Contains(std::string_view data) const {
    bool all = true;
    ForEachPosition(data, [&](std::uint64_t p) {
        all = (bits_[static_cast<std::size_t>(p / 64)] & (std::uint64_t{1} << (p % 64))) != 0;
        return all;
    });
    return all;
}

void BloomFilter::Clear() { std::fill(bits_.begin(), bits_.end(), 0); }

UniqueKeysTracker::UniqueKeysTracker(std::size_t cache_size) : cache_size_(cache_size), filter_(cache_size, 0.01) {}

bool UniqueKeysTracker::Track(const std::string& key, const std::string& feature) {
    std::string id = feature;
    id.push_back('\0');
    id += key;
    if (filter_.Contains(id)) return false;
    const bool inserted = cache_[feature].insert(key).second;
    filter_.Add(id);
    if (inserted) ++current_size_;
    return true;
}

std::pair<UniqueKeysTracker::Keys, std::size_t> UniqueKeysTracker::PopAll() {
    const std::size_t size = current_size_;
    current_size_ = 0;
    Keys out;
    out.swap(cache_);
    return {std::move(out), size};
}

std::size_t UniqueKeysTracker::Restore(const std::string& feature, const std::vector<std::string>& keys,
                                       std::size_t limit) {
    std::size_t dropped = 0;
    auto& entry = cache_[feature];
    for (const auto& key : keys) {
        if (entry.count(key) != 0) continue;
        if (current_size_ >= limit) {
            ++dropped;
            continue;
        }
        entry.insert(key);
        ++current_size_;
    }
    if (dropped > 0 && entry.empty()) cache_.erase(feature);
    return dropped;
}

ImpressionsManager::ImpressionsManager(ImpressionsMode mode, std::size_t observer_size)
    : strategy_(mode, observer_size), none_strategy_(ImpressionsMode::kNone) {}

std::pair<ProcessedImpressions, std::size_t> ImpressionsManager::Process(
    std::vector<std::pair<Impression, bool>> impressions, std::int64_t now_ms) {
    const std::size_t total = impressions.size();
    ProcessedImpressions all;
    for (auto& [impression, disabled] : impressions) {
        Strategy& strategy = disabled ? none_strategy_ : strategy_;
        ProcessedImpressions one = strategy.Process({std::move(impression)}, now_ms);
        auto append = [](auto& to, auto& from) {
            to.insert(to.end(), std::make_move_iterator(from.begin()), std::make_move_iterator(from.end()));
        };
        append(all.to_log, one.to_log);
        append(all.for_listener, one.for_listener);
        append(all.to_count, one.to_count);
        append(all.unique_keys, one.unique_keys);
    }
    const std::size_t deduped = total - all.to_log.size();
    return {std::move(all), deduped};
}

}  // namespace split::core
