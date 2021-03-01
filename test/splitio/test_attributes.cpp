#include "splitio/attributes.hpp"
#include "catch2/catch.hpp"

#include<string>

TEST_CASE("Attributes basic usage", "[attributes]")
{
    auto attrs = splitio::Attributes{
        {"a1", "someString"},
                    {"a2", static_cast<int64_t>(123)},
        {"a3", true},
        {"a4", std::vector<std::string>{"str1", "str2"}}
    };

    const auto* a1 = attrs.get<std::string>("a1");
    REQUIRE(a1 != nullptr);
    REQUIRE(*a1 == "someString");

    const auto* a2 = attrs.get<int64_t>("a2");
    REQUIRE(a2 != nullptr);
    REQUIRE(*a2 == 123L);

    const auto* a3 = attrs.get<bool>("a3");
    REQUIRE(a3 != nullptr);
    REQUIRE(*a3);

    const auto* a4 = attrs.get<std::vector<std::string>>("a4");
    REQUIRE(a4 != nullptr);
    REQUIRE(*a4 == std::vector<std::string>{"str1", "str2"});
}
