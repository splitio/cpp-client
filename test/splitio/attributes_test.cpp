#include "splitio/attributes.hpp"
#include "splitio/util/wrappers/optional.hpp"

#include <string>
#include <vector>

#include "catch2/catch.hpp"

TEST_CASE("Attributes",  "basic usage") {
    splitio::Attributes attrs;
    attrs.put("Name", "Mario");
    attrs.put("Age", double(23));
    attrs.put("Colors", std::vector<std::string>{"red", "green", "blue"});
    attrs.put("Numbers", std::vector<double>{1, 2, 3, 4.56, 7});

    auto name = attrs.get<std::string>("Name");
    REQUIRE(name.has_value());
    REQUIRE(name.value() == "Mario");

    auto age = attrs.get<double>("Age");
    REQUIRE(age.has_value());
    REQUIRE(age.value() == 23);

    auto colors = attrs.get<std::vector<std::string>>("Colors");
    REQUIRE(colors.has_value());
    REQUIRE(colors.value() == std::vector<std::string>{"red", "green", "blue"});

    auto numbers = attrs.get<std::vector<double>>("Numbers");
    REQUIRE(numbers.has_value());
    REQUIRE(numbers.value() == std::vector<double>{1, 2, 3, 4.56, 7});
}
