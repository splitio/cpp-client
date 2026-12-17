#include "core/hash.hpp"

#include "core/unicode.hpp"

namespace split::core {

namespace {

constexpr std::uint32_t Rotl32(std::uint32_t x, int r) noexcept { return (x << r) | (x >> (32 - r)); }
constexpr std::uint64_t Rotl64(std::uint64_t x, int r) noexcept { return (x << r) | (x >> (64 - r)); }

std::uint32_t Load32(const unsigned char* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

std::uint64_t Load64(const unsigned char* p) noexcept {
    std::uint64_t v = 0;
    for (int i = 7; i >= 0; --i) {
        v = (v << 8) | p[i];
    }
    return v;
}

std::uint32_t Fmix32(std::uint32_t h) noexcept {
    h ^= h >> 16;
    h *= 0x85ebca6bU;
    h ^= h >> 13;
    h *= 0xc2b2ae35U;
    return h ^ (h >> 16);
}

std::uint64_t Fmix64(std::uint64_t k) noexcept {
    k ^= k >> 33;
    k *= 0xff51afd7ed558ccdULL;
    k ^= k >> 33;
    k *= 0xc4ceb9fe1a85ec53ULL;
    return k ^ (k >> 33);
}

// Python's legacy.as_int32, including its quirk of leaving -2^31-1 and 2^31 unwrapped.
std::int64_t AsInt32(std::int64_t value) noexcept {
    if (value < -2147483649LL || value > 2147483648LL) {
        // Unsigned addition gives the same low 32 bits without overflowing at either int64 endpoint.
        const auto offset = static_cast<std::uint64_t>(value) + 2147483648ULL;
        const auto wrapped = static_cast<std::uint32_t>(offset);
        return static_cast<std::int64_t>(wrapped) - 2147483648LL;
    }
    return value;
}

}  // namespace

HashAlgorithm HashAlgorithmFromRaw(std::optional<std::int64_t> algo) noexcept {
    return algo && *algo == 2 ? HashAlgorithm::kMurmur : HashAlgorithm::kLegacy;
}

std::int64_t LegacyHash(std::string_view key, std::int64_t seed) {
    std::int64_t current = 0;
    for (char32_t ch : DecodeUtf8(key)) {
        // AsInt32 bounds its result to [-2^31-1, 2^31], so this product is at most 66,571,993,119
        // in magnitude. The intermediate arithmetic cannot overflow int64; wrapping is deliberately 32-bit.
        const std::int64_t previous = AsInt32(current);
        const std::int64_t product = 31 * previous;
        current = AsInt32(AsInt32(product) + static_cast<std::int64_t>(ch));
    }
    return AsInt32(current ^ AsInt32(seed));
}

std::uint32_t Murmur332(std::string_view key, std::int64_t seed) noexcept {
    constexpr std::uint32_t kC1 = 0xcc9e2d51U;
    constexpr std::uint32_t kC2 = 0x1b873593U;
    const auto* data = reinterpret_cast<const unsigned char*>(key.data());
    const std::size_t len = key.size();
    std::uint32_t h1 = static_cast<std::uint32_t>(seed);
    const std::size_t blocks = len / 4;
    for (std::size_t i = 0; i < blocks; ++i) {
        std::uint32_t k1 = Load32(data + i * 4);
        k1 = Rotl32(k1 * kC1, 15) * kC2;
        h1 ^= k1;
        h1 = Rotl32(h1, 13) * 5 + 0xe6546b64U;
    }
    const unsigned char* tail = data + blocks * 4;
    const std::size_t rest = len & 3;
    std::uint32_t k1 = 0;
    for (std::size_t i = 0; i < rest; ++i) {
        k1 |= static_cast<std::uint32_t>(tail[i]) << (8 * i);
    }
    if (rest != 0) {
        k1 = Rotl32(k1 * kC1, 15) * kC2;
        h1 ^= k1;
    }
    h1 ^= static_cast<std::uint32_t>(len);
    return Fmix32(h1);
}

std::uint64_t Murmur3128X64(std::string_view key, std::uint32_t seed) noexcept {
    constexpr std::uint64_t kC1 = 0x87c37b91114253d5ULL;
    constexpr std::uint64_t kC2 = 0x4cf5ad432745937fULL;
    const auto* data = reinterpret_cast<const unsigned char*>(key.data());
    const std::size_t len = key.size();
    std::uint64_t h1 = seed;
    std::uint64_t h2 = seed;
    const std::size_t blocks = len / 16;
    for (std::size_t i = 0; i < blocks; ++i) {
        std::uint64_t k1 = Load64(data + i * 16);
        std::uint64_t k2 = Load64(data + i * 16 + 8);
        k1 = Rotl64(k1 * kC1, 31) * kC2;
        h1 ^= k1;
        h1 = (Rotl64(h1, 27) + h2) * 5 + 0x52dce729ULL;
        k2 = Rotl64(k2 * kC2, 33) * kC1;
        h2 ^= k2;
        h2 = (Rotl64(h2, 31) + h1) * 5 + 0x38495ab5ULL;
    }
    const unsigned char* tail = data + blocks * 16;
    const std::size_t rest = len & 15;
    std::uint64_t k1 = 0;
    std::uint64_t k2 = 0;
    for (std::size_t i = 0; i < rest; ++i) {
        if (i < 8) {
            k1 |= static_cast<std::uint64_t>(tail[i]) << (8 * i);
        } else {
            k2 |= static_cast<std::uint64_t>(tail[i]) << (8 * (i - 8));
        }
    }
    if (rest > 8) {
        k2 = Rotl64(k2 * kC2, 33) * kC1;
        h2 ^= k2;
    }
    if (rest != 0) {
        k1 = Rotl64(k1 * kC1, 31) * kC2;
        h1 ^= k1;
    }
    h1 ^= static_cast<std::uint64_t>(len);
    h2 ^= static_cast<std::uint64_t>(len);
    h1 += h2;
    h2 += h1;
    h1 = Fmix64(h1);
    h2 = Fmix64(h2);
    return h1 + h2;
}

std::uint32_t Bucket(std::string_view key, std::int64_t seed, HashAlgorithm algo) {
    std::uint64_t hash = 0;
    if (algo == HashAlgorithm::kMurmur) {
        hash = Murmur332(key, seed);
    } else {
        const std::int64_t h = LegacyHash(key, seed);
        hash = h < 0 ? static_cast<std::uint64_t>(-(h + 1)) + 1 : static_cast<std::uint64_t>(h);
    }
    return static_cast<std::uint32_t>(hash % 100) + 1;
}

}  // namespace split::core
