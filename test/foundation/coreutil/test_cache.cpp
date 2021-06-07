#include <catch2/catch.hpp>

#include <chrono>
#include <splitio/foundation/coreutil/cache.hpp>
#include <splitio/foundation/coreutil/expected.hpp>

#include <string>

// containers
#include <thread>
#include <vector>
#include <list>

using splitio::foundation::coreutil::Cache;
using splitio::foundation::coreutil::policies::eviction::LRUEviction;
using splitio::foundation::coreutil::policies::eviction::None;
using splitio::foundation::coreutil::policies::expiration::TimedExpiration;
using NoConcurency = splitio::foundation::coreutil::policies::concurrency::None;
using splitio::foundation::coreutil::Expected;


class Populator
{
    public:
    enum class Error { E1, E2 };
    using error_t = Error;

    Expected<std::string, error_t> get(const std::string& key) { return key + std::to_string(counter_++); }

    private:
    int64_t counter_{0};

};

TEST_CASE("basic cache usage", "[cache]")
{


    using SimpleCache = Cache<std::string, std::string, Populator>;

    SimpleCache cache1{Populator()};
    auto s1{cache1.get("key")};
    REQUIRE(s1.has_result());
    REQUIRE(s1.result() == "key0");

    auto s2{cache1.get("key")};
    REQUIRE(s2.has_result());
    REQUIRE(s2.result() == "key0");

    auto s3{cache1.get("another_key")};
    REQUIRE(s3.has_result());
    REQUIRE(s3.result() == "another_key1");
}

template<typename Key>
using Size5LRU = LRUEviction<5, Key>;

TEST_CASE("lru cache usage", "[cache]")
{
    using LRUCache = Cache<std::string, std::string, Populator, NoConcurency, Size5LRU>;
    LRUCache cache{Populator()};

    for (size_t x{0}; x < 6; x++) {
        auto res{cache.get("key" + std::to_string(x))};
        REQUIRE(res.has_result());
        REQUIRE(res.result() == "key" + std::to_string(x) + std::to_string(x));
    }

    // key0 should have been evicted, and when fetched return `key6`
    auto s1{cache.get("key0")};
    REQUIRE(s1.has_result());
    REQUIRE(s1.result() == "key06");
}

template<typename Key>
using Expiration500ms = TimedExpiration<500, Key>;

TEST_CASE("timed expiration cache usage", "[cache]")
{
    using LRUCache = Cache<std::string, std::string, Populator, NoConcurency, None, Expiration500ms>;
    LRUCache cache{Populator()};

    auto s1{cache.get("key0")};
    REQUIRE(s1.has_result());
    REQUIRE(s1.result() == "key00");

    auto s2{cache.get("key0")};
    REQUIRE(s2.has_result());
    REQUIRE(s2.result() == "key00");

    std::this_thread::sleep_for(std::chrono::milliseconds{501});

    // after 500ms, the key expires and it should be fetched again (now has a different value).
    auto s3{cache.get("key0")};
    REQUIRE(s3.has_result());
    REQUIRE(s3.result() == "key01");
}
