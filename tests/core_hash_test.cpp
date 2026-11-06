#include <cstdint>
#include <string>

#include "check.hpp"
#include "core/hash.hpp"

using namespace split::core;

SPLIT_TEST(hash_known_vectors) {
    CHECK_EQ(Murmur332("aUfEsdPN1twuEjff9Sl", 467569525), 2488980051U);
    CHECK_EQ(Bucket("aUfEsdPN1twuEjff9Sl", 467569525, HashAlgorithm::kMurmur), 52U);
    CHECK_EQ(LegacyHash("oHDuTSey2rdeIP2P", 973529038), -446921171LL);
    CHECK_EQ(Bucket("oHDuTSey2rdeIP2P", 973529038, HashAlgorithm::kLegacy), 72U);
    CHECK_EQ(Murmur3128X64("3b79c3ba-45c5-7b16-b538-393872033dfb", 4011855364U), 12923653027933689790ULL);
}

SPLIT_TEST(hash_algo_defaults_to_legacy) {
    CHECK(HashAlgorithmFromRaw(std::nullopt) == HashAlgorithm::kLegacy);
    CHECK(HashAlgorithmFromRaw(7) == HashAlgorithm::kLegacy);
    CHECK(HashAlgorithmFromRaw(2) == HashAlgorithm::kMurmur);
}

SPLIT_TEST(hash_negative_seed_truncates_to_32_bits) { CHECK_EQ(Murmur332("key", -1), Murmur332("key", 0xFFFFFFFFLL)); }

SPLIT_TEST(hash_bucket_is_in_range) {
    for (int i = 0; i < 1000; ++i) {
        const std::string key = "k" + std::to_string(i);
        const auto m = Bucket(key, i * 7919 - 500000, HashAlgorithm::kMurmur);
        const auto l = Bucket(key, i * 7919 - 500000, HashAlgorithm::kLegacy);
        CHECK(m >= 1 && m <= 100);
        CHECK(l >= 1 && l <= 100);
    }
}

SPLIT_TEST(hash_invalid_utf8_does_not_throw) {
    const std::string bad("\xff\xfe\xc3", 3);
    CHECK(Bucket(bad, 1, HashAlgorithm::kLegacy) >= 1);
    CHECK(Bucket(bad, 1, HashAlgorithm::kMurmur) >= 1);
}
