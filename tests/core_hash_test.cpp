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
// Murmur3 (32 and 128) and the legacy hash for every tail length 0..15 and across block
// boundaries, with expected values taken from the Python SDK's own hash functions.
SPLIT_TEST(hash_matches_the_python_sdk_for_every_tail_length) {
    struct Row {
        const char* key;
        std::int64_t seed;
        std::uint32_t m32;
        std::uint64_t m128;
        std::int64_t legacy;
    };
    static const Row rows[] = {
        {"", 0LL, 0U, 0ULL, 0LL},
        {"", 467569525LL, 3841600424U, 5354299282933573755ULL, 467569525LL},
        {"a", 0LL, 1009084850U, 9607679276477937801ULL, 97LL},
        {"a", 467569525LL, 908961841U, 6196012648411402378ULL, 467569428LL},
        {"ab", 0LL, 2613040991U, 10631611042442844974ULL, 3105LL},
        {"ab", 467569525LL, 1429313595U, 975853958717863834ULL, 467568468LL},
        {"abc", 0LL, 3017643002U, 13012657714217449575ULL, 96354LL},
        {"abc", 467569525LL, 875791198U, 6231189475422824076ULL, 467661591LL},
        {"abcd", 0LL, 1139631978U, 13293420856045129039ULL, 2987074LL},
        {"abcd", 467569525LL, 1115661243U, 7266480133699258272ULL, 468918071LL},
        {"abcde", 0LL, 3902511862U, 2321271983248423864ULL, 92599395LL},
        {"abcde", 467569525LL, 2094315102U, 3092080468914237540ULL, 509247254LL},
        {"abcdef", 0LL, 1635893381U, 16464463970529689429ULL, -1424385949LL},
        {"abcdef", 467569525LL, 3738195820U, 1595576729567264360ULL, -1329130730LL},
        {"abcdefg", 0LL, 2285673222U, 12019315343699666073ULL, -1206291356LL},
        {"abcdefg", 467569525LL, 1510574781U, 492183753159993711ULL, -1547174127LL},
        {"abcdefgh", 0LL, 1239272644U, 14738604482492337154ULL, 1259673732LL},
        {"abcdefgh", 467569525LL, 101651151U, 8811017817485657743ULL, 1355518961LL},
        {"abcdefghi", 0LL, 1108608752U, 380484692874131812ULL, 395180133LL},
        {"abcdefghi", 467569525LL, 4074401364U, 17652737835560205727ULL, 206795536LL},
        {"abcdefghij", 0LL, 2291300241U, 13168906898800348313ULL, -634317659LL},
        {"abcdefghij", 467569525LL, 905136460U, 4784993173850674066ULL, -1041260592LL},
        {"abcdefghijk", 0LL, 1597711839U, 12147845062343564546ULL, 1810989158LL},
        {"abcdefghijk", 467569525LL, 2174750259U, 14618053085432377095ULL, 1882131219LL},
        {"abcdefghijkl", 0LL, 2741976359U, 10300747961104785812ULL, 306089158LL},
        {"abcdefghijkl", 467569525LL, 1272297900U, 2558352757633440034ULL, 165676979LL},
        {"abcdefghijklm", 0LL, 4061271579U, 1605577856027523699ULL, 898829415LL},
        {"abcdefghijklm", 467569525LL, 3853113784U, 10573908193920299060ULL, 776832786LL},
        {"abcdefghijklmn", 0LL, 4166151664U, 10507061379759044064ULL, 2093908199LL},
        {"abcdefghijklmn", 467569525LL, 212732023U, 6774559102795665466ULL, 1729104786LL},
        {"abcdefghijklmno", 0LL, 2634676178U, 9997468155419308027ULL, 486644840LL},
        {"abcdefghijklmno", 467569525LL, 3931807793U, 5970302293868163563ULL, 115283741LL},
        {"abcdefghijklmnop", 0LL, 3881996781U, 14180213048082216739ULL, -2093879032LL},
        {"abcdefghijklmnop", 467569525LL, 2905896844U, 15392067792460208497ULL, -1729136003LL},
        {"abcdefghijklmnopq", 0LL, 3060096586U, 8459014091212432983ULL, -485740439LL},
        {"abcdefghijklmnopq", 467569525LL, 4018235977U, 10733400573632920394ULL, -120407268LL},
        {"abcdefghijklmnopqr", 0LL, 3256461460U, 8642562632588429904ULL, 2121915689LL},
        {"abcdefghijklmnopqr", 467569525LL, 3319202550U, 14351507100619465291ULL, 1705465436LL},
        {"abcdefghijklmnopqrs", 0LL, 2243910593U, 1553948733687623048ULL, 1354877034LL},
        {"abcdefghijklmnopqrs", 467569525LL, 329626873U, 14897639960860107329ULL, 1260339999LL},
        {"abcdefghijklmnopqrstuvwxyz01234", 0LL, 3141901545U, 5471981472859969704ULL, -359756059LL},
        {"abcdefghijklmnopqrstuvwxyz01234", 467569525LL, 2953745966U, 1385244789005454113ULL, -246413936LL},
        {"abcdefghijklmnopqrstuvwxyz012345", 0LL, 3511563142U, 1630628199398509283ULL, 1732464112LL},
        {"abcdefghijklmnopqrstuvwxyz012345", 467569525LL, 3420696621U, 15992017797702374741ULL, 2090714757LL},
        {"abcdefghijklmnopqrstuvwxyz0123456", 0LL, 1871145655U, 17196416333647536264ULL, -2128187322LL},
        {"abcdefghijklmnopqrstuvwxyz0123456", 467569525LL, 1687977812U, 12047729969596067269ULL, -1694958797LL},
        {"abcdefghijklmnopqrstuvwxyz0123456789", 0LL, 1531718678U, 17463111482660052538ULL, 1478768498LL},
        {"abcdefghijklmnopqrstuvwxyz0123456789", 467569525LL, 3768296433U, 5672677453425294360ULL, 1140505607LL},
    };
    for (const Row& r : rows) {
        CHECK_EQ(Murmur332(r.key, r.seed), r.m32);
        CHECK_EQ(Murmur3128X64(r.key, static_cast<std::uint32_t>(r.seed)), r.m128);
        CHECK_EQ(LegacyHash(r.key, r.seed), r.legacy);
    }
}

SPLIT_TEST(hash_legacy_extreme_seeds_do_not_overflow_intermediate_arithmetic) {
    const std::string ascii(100, 'z');
    CHECK_EQ(LegacyHash(ascii, INT64_MIN), 921283200LL);
    CHECK_EQ(LegacyHash(ascii, INT64_MAX), -921283201LL);
    const std::string unicode =
        "é日本é日本é日本é日本é日本é日本é日本é日本é日本é日本é日本é日本é日本é日本é日本é日本é日本é日本é日本é日本é日本é日本"
        "é日本é日本é日本é日本é日本é日本é日本é日本";
    CHECK_EQ(LegacyHash(unicode, INT64_MIN), 517106176LL);
    CHECK_EQ(LegacyHash(unicode, INT64_MAX), -517106177LL);
}

SPLIT_TEST(hash_legacy_matches_the_python_sdk_for_wrapping_values) {
    struct Row {
        const char* key;
        std::int64_t seed;
        std::int64_t legacy;
    };
    static const Row rows[] = {
        {"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", -7LL, -1042809479LL},
        {"zzzzzzzzzzzz", 2147483648LL, -1050006656LL},
        {"Zz9Zz9Zz9Zz9Zz9Zz9Zz9Zz9Zz9Zz9", -2147483649LL, -947776225LL},
        {"é日本", 12345LL, 1054889LL},
    };
    for (const Row& r : rows) CHECK_EQ(LegacyHash(r.key, r.seed), r.legacy);
}
