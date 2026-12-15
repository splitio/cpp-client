#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "check.hpp"
#include "core/impressions.hpp"

using split::core::Counter;
using split::core::Impression;
using split::core::ImpressionsMode;
using split::core::kHourMs;
using split::core::LruCache;
using split::core::Strategy;

namespace {

Impression Make(const std::string& key, const std::string& feature, std::int64_t time) {
    Impression i;
    i.key_name = key;
    i.feature = feature;
    i.treatment = "on";
    i.label = "default rule";
    i.change_number = 123;
    i.time = time;
    return i;
}

constexpr std::int64_t kT0 = 1699992000000;  // on an hour boundary

}  // namespace

SPLIT_TEST(impressions_truncate_time_to_hour) {
    CHECK_EQ(split::core::TruncateTime(kT0 + 59 * 60 * 1000), kT0);
    CHECK_EQ(split::core::TruncateTime(kT0 + kHourMs), kT0 + kHourMs);
    // before 1970 the result stays at or before the input, and an exact hour stays put
    CHECK_EQ(split::core::TruncateTime(-1), -kHourMs);
    CHECK_EQ(split::core::TruncateTime(-kHourMs), -kHourMs);
    CHECK_EQ(split::core::TruncateTime(-kHourMs - 1), -2 * kHourMs);
    CHECK_EQ(split::core::TruncateTime(0), static_cast<std::int64_t>(0));
}

SPLIT_TEST(impressions_hash_input_fills_unknown_fields) {
    Impression i;
    CHECK_EQ(split::core::HashInput(i), std::string("UNKNOWN:UNKNOWN:UNKNOWN:UNKNOWN:0"));
    CHECK_EQ(split::core::HashInput(Make("k", "f", kT0)), std::string("k:f:on:default rule:123"));
}

SPLIT_TEST(impressions_lru_evicts_least_recently_used) {
    LruCache cache(2);
    CHECK(!cache.TestAndSet(1, 10));
    CHECK(!cache.TestAndSet(2, 20));
    CHECK(cache.TestAndSet(1, 11) == 10);  // 1 is now most recent
    CHECK(!cache.TestAndSet(3, 30));       // evicts 2
    CHECK_EQ(cache.Size(), static_cast<std::size_t>(2));
    CHECK(!cache.TestAndSet(2, 21));
    CHECK(cache.TestAndSet(3, 31) == 30);
}

SPLIT_TEST(impressions_optimized_dedupes_within_the_hour) {
    Strategy s(ImpressionsMode::kOptimized);
    auto first = s.Process({Make("k", "f", kT0)}, kT0);
    CHECK_EQ(first.to_log.size(), static_cast<std::size_t>(1));
    CHECK(first.to_count.empty());
    auto again = s.Process({Make("k", "f", kT0 + 1000)}, kT0 + 1000);
    CHECK(again.to_log.empty());
    CHECK_EQ(again.to_count.size(), static_cast<std::size_t>(1));
    CHECK_EQ(again.for_listener.size(), static_cast<std::size_t>(1));
    CHECK(again.for_listener[0].previous_time == kT0);
    auto next_hour = s.Process({Make("k", "f", kT0 + kHourMs)}, kT0 + kHourMs);
    CHECK_EQ(next_hour.to_log.size(), static_cast<std::size_t>(1));
}

SPLIT_TEST(impressions_properties_skip_dedupe) {
    Strategy s(ImpressionsMode::kOptimized);
    Impression with_props = Make("k", "f", kT0);
    with_props.properties = "{\"a\":1}";
    CHECK_EQ(s.Process({with_props}, kT0).to_log.size(), static_cast<std::size_t>(1));
    CHECK_EQ(s.Process({with_props}, kT0).to_log.size(), static_cast<std::size_t>(1));
}

SPLIT_TEST(impressions_debug_logs_everything) {
    Strategy s(ImpressionsMode::kDebug);
    s.Process({Make("k", "f", kT0)}, kT0);
    auto again = s.Process({Make("k", "f", kT0)}, kT0);
    CHECK_EQ(again.to_log.size(), static_cast<std::size_t>(1));
    CHECK(again.to_count.empty());
}

SPLIT_TEST(impressions_none_counts_and_tracks_unique_keys) {
    Strategy s(ImpressionsMode::kNone);
    auto out = s.Process({Make("k1", "f", kT0), Make("k2", "f", kT0)}, kT0);
    CHECK(out.to_log.empty());
    CHECK_EQ(out.to_count.size(), static_cast<std::size_t>(2));
    CHECK_EQ(out.unique_keys.size(), static_cast<std::size_t>(2));
    CHECK(out.unique_keys[0] == std::make_pair(std::string("k1"), std::string("f")));
}

SPLIT_TEST(impressions_counter_groups_by_feature_and_hour) {
    Counter c;
    c.Track({Make("a", "f", kT0), Make("b", "f", kT0 + 10), Make("c", "g", kT0 + kHourMs)}, 1);
    auto counts = c.PopAll();
    std::sort(counts.begin(), counts.end(), [](const auto& x, const auto& y) {
        return x.feature != y.feature ? x.feature < y.feature : x.time_frame < y.time_frame;
    });
    CHECK_EQ(counts.size(), static_cast<std::size_t>(2));
    CHECK_EQ(counts[0].feature, std::string("f"));
    CHECK_EQ(counts[0].count, static_cast<std::int64_t>(2));
    CHECK_EQ(counts[1].time_frame, kT0 + kHourMs);
    CHECK(c.PopAll().empty());
    c.Restore(counts);
    CHECK_EQ(c.PopAll().size(), static_cast<std::size_t>(2));
}

SPLIT_TEST(impressions_unique_keys_tracker_dedupes_pairs) {
    split::core::UniqueKeysTracker tracker(2);
    CHECK(tracker.Track("k1", "f"));
    CHECK(!tracker.Track("k1", "f"));
    CHECK(tracker.Track("k2", "f"));
    CHECK(tracker.Track("k1", "g"));
    CHECK(tracker.IsFull());
    auto [keys, size] = tracker.PopAll();
    CHECK(keys["f"].size() == 2 && keys["g"].size() == 1 && size == 3);
    CHECK(!tracker.Track("k1", "f"));
    tracker.ClearFilter();
    CHECK(tracker.Track("k1", "f"));
    tracker.Restore("f", {"k1", "k9"});
    CHECK_EQ(tracker.PopAll().second, static_cast<std::size_t>(2));
}

SPLIT_TEST(impressions_unique_keys_do_not_recount_pending_keys_after_filter_clear) {
    split::core::UniqueKeysTracker tracker(100);
    CHECK_EQ(tracker.Restore("f", {"k1"}), static_cast<std::size_t>(0));
    tracker.ClearFilter();
    CHECK(tracker.Track("k1", "f"));
    CHECK_EQ(tracker.Size(), static_cast<std::size_t>(1));
    CHECK_EQ(tracker.PopAll().second, static_cast<std::size_t>(1));
}

SPLIT_TEST(impressions_bloom_filter_has_no_false_negatives) {
    split::core::BloomFilter filter(1000, 0.01);
    for (int i = 0; i < 1000; ++i) filter.Add("key" + std::to_string(i));
    int false_positives = 0;
    for (int i = 0; i < 1000; ++i) {
        CHECK(filter.Contains("key" + std::to_string(i)));
        false_positives += filter.Contains("other" + std::to_string(i)) ? 1 : 0;
    }
    CHECK(false_positives < 50);
}

SPLIT_TEST(impressions_manager_routes_disabled_flags_to_none_mode) {
    split::core::ImpressionsManager manager(ImpressionsMode::kDebug);
    auto [out, deduped] = manager.Process({{Make("k", "a", 1), false}, {Make("k", "b", 1), true}}, 1);
    CHECK(out.to_log.size() == 1 && out.to_log[0].feature == "a");
    CHECK(out.unique_keys == (std::vector<std::pair<std::string, std::string>>{{"k", "b"}}));
    CHECK(out.to_count.size() == 1 && out.for_listener.size() == 2 && deduped == 1);
}

SPLIT_TEST(impressions_mode_parsing_is_case_insensitive) {
    CHECK(split::core::ParseImpressionsMode("DEBUG") == ImpressionsMode::kDebug);
    CHECK(split::core::ParseImpressionsMode("none") == ImpressionsMode::kNone);
    CHECK(split::core::ParseImpressionsMode("bogus") == ImpressionsMode::kOptimized);
}

SPLIT_TEST(impressions_lru_stays_at_its_size_and_clears) {
    LruCache cache(3);
    for (std::uint64_t k = 1; k <= 10; ++k) CHECK(!cache.TestAndSet(k, static_cast<std::int64_t>(k)));
    CHECK_EQ(cache.Size(), static_cast<std::size_t>(3));
    // the three newest are kept, the others were forgotten
    CHECK(cache.TestAndSet(10, 100) == 10);
    CHECK(!cache.TestAndSet(1, 1));
    cache.Clear();
    CHECK_EQ(cache.Size(), static_cast<std::size_t>(0));
    CHECK(!cache.TestAndSet(10, 5));
}

SPLIT_TEST(impressions_bloom_filter_forgets_everything_when_cleared) {
    split::core::BloomFilter filter(100, 0.01);
    for (int i = 0; i < 50; ++i) filter.Add("key" + std::to_string(i));
    filter.Clear();
    for (int i = 0; i < 50; ++i) CHECK(!filter.Contains("key" + std::to_string(i)));
}

SPLIT_TEST(impressions_unique_keys_do_not_collide_across_feature_and_key_boundaries) {
    split::core::UniqueKeysTracker tracker(100);
    CHECK(tracker.Track("c", "ab"));
    CHECK(tracker.Track("bc", "a"));
    CHECK(tracker.Track("", "abc"));
    CHECK(tracker.Track("abc", ""));
    CHECK_EQ(tracker.Size(), static_cast<std::size_t>(4));
}

SPLIT_TEST(impressions_unique_keys_restore_stops_at_the_limit) {
    split::core::UniqueKeysTracker tracker(100);
    // nothing is held yet: the first two fit, the third is dropped, and keys already held are not recounted
    CHECK_EQ(tracker.Restore("f", {"k1", "k2", "k3"}, 2), static_cast<std::size_t>(1));
    CHECK_EQ(tracker.Size(), static_cast<std::size_t>(2));
    CHECK_EQ(tracker.Restore("f", {"k1", "k2"}, 2), static_cast<std::size_t>(0));
    CHECK_EQ(tracker.Size(), static_cast<std::size_t>(2));
    // a feature whose keys were all dropped leaves nothing behind
    CHECK_EQ(tracker.Restore("g", {"x"}, 2), static_cast<std::size_t>(1));
    auto [keys, size] = tracker.PopAll();
    CHECK_EQ(size, static_cast<std::size_t>(2));
    CHECK(keys.count("g") == 0);
    CHECK(keys.count("f") == 1);
}

SPLIT_TEST(impressions_counter_restore_merges_and_stops_at_the_limit) {
    Counter c;
    using split::core::CountPerFeature;
    const std::vector<CountPerFeature> counts{{"f", kT0, 2}, {"g", kT0, 3}, {"h", kT0, 4}};
    CHECK_EQ(c.Restore(counts, 2), static_cast<std::size_t>(1));
    CHECK_EQ(c.Size(), static_cast<std::size_t>(2));
    // a count for an entry already held is added even at the limit
    CHECK_EQ(c.Restore({{"f", kT0, 5}}, 2), static_cast<std::size_t>(0));
    auto popped = c.PopAll();
    std::int64_t total = 0;
    for (const auto& p : popped) total += p.count;
    CHECK_EQ(total, static_cast<std::int64_t>(2 + 3 + 5));
}

SPLIT_TEST(impressions_manager_keeps_unique_keys_and_counts_for_every_routed_impression) {
    split::core::ImpressionsManager manager(ImpressionsMode::kOptimized);
    auto [out, deduped] = manager.Process(
        {{Make("k1", "a", kT0), true}, {Make("k2", "b", kT0), true}, {Make("k3", "c", kT0), false}}, kT0);
    CHECK_EQ(out.unique_keys.size(), static_cast<std::size_t>(2));
    CHECK_EQ(out.to_count.size(), static_cast<std::size_t>(2));
    CHECK_EQ(out.to_log.size(), static_cast<std::size_t>(1));
    CHECK_EQ(out.for_listener.size(), static_cast<std::size_t>(3));
    CHECK_EQ(deduped, static_cast<std::size_t>(2));
}
