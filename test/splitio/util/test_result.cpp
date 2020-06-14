#include "splitio/util/result.hpp"
#include "catch2/catch.hpp"

using splitio::util::Result;

TEST_CASE("Result basic usage", "[result]")
{
    using StringResult = Result<std::string>;
    auto res1 = StringResult("someString");
    REQUIRE(res1.ok());
    REQUIRE(res1.get() == "someString");

    auto res2 = StringResult();
    REQUIRE_FALSE(res2.ok());
    REQUIRE(res2.error() == StringResult::error_t::EMPTY);
    REQUIRE(res2.get().empty());

    auto res3 = StringResult(StringResult::error_t::FAIL);
    REQUIRE_FALSE(res3.ok());
    REQUIRE(res3.error() == StringResult::error_t::FAIL);
    REQUIRE(res3.get().empty());
}

TEST_CASE("Result copy & move construction assertion", "[result]")
{
    using StringResult = Result<std::string>;
    std::string some_string("someLargeStringThatBypassesSSO");
    const char* original_address = some_string.c_str();
    SECTION("copy constructor should have different address") {
        auto result = StringResult(some_string);
        REQUIRE(reinterpret_cast<const void*>(original_address) != reinterpret_cast<const void*>(result.get().c_str()));
    }

    SECTION("move constructor should have the same address") {
        auto result = StringResult(std::move(some_string));
        REQUIRE(reinterpret_cast<const void*>(original_address) == reinterpret_cast<const void*>(result.get().c_str()));
    }
}
