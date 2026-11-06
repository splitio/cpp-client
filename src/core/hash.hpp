#ifndef SPLIT_CORE_HASH_HPP_
#define SPLIT_CORE_HASH_HPP_

#include <cstdint>
#include <optional>
#include <string_view>

namespace split::core {

// Hash algorithm used by a flag (`algo` field). Unknown or missing values mean Legacy.
enum class HashAlgorithm { kLegacy, kMurmur };

HashAlgorithm HashAlgorithmFromRaw(std::optional<std::int64_t> algo) noexcept;

// Legacy (Java String.hashCode-style) hash over Unicode code points.
std::int64_t LegacyHash(std::string_view key, std::int64_t seed);

// MurmurHash3 x86 32-bit over the UTF-8 bytes of `key`. The seed is truncated to 32 bits.
std::uint32_t Murmur332(std::string_view key, std::int64_t seed) noexcept;

// First 64 bits of MurmurHash3 x64 128-bit over the UTF-8 bytes of `key`
// (used for impression dedupe keys).
std::uint64_t Murmur3128X64(std::string_view key, std::uint32_t seed) noexcept;

// Bucket in 1..=100 for a key: abs(hash) % 100 + 1.
std::uint32_t Bucket(std::string_view key, std::int64_t seed, HashAlgorithm algo);

}  // namespace split::core

#endif
