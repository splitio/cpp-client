#include <catch2/catch.hpp>

#include <splitio/foundation/http/headers.hpp>
#include <map>
#include <vector>
#include <sstream>


TEST_CASE("Http - Headers basic usage", "[HTTP]")
{
    using MapHeaders = splitio::foundation::http::BasicHeaders<std::map>;
    MapHeaders h;
    REQUIRE(h.empty());
    REQUIRE(h.size() == 0);

    h.set("h1", "v1");
    h.set("h2", "v2");
    h.set("h3", "v3");
    h.set("h4", "v4");
    REQUIRE(!h.empty());
    REQUIRE(h.size() == 4);

    REQUIRE(h.get("h1") == "v1");
    REQUIRE(h.get("h2") == "v2");
    REQUIRE(h.get("h3") == "v3");
    REQUIRE(h.get("h4") == "v4");

    std::vector<std::string> seen;
    for (const auto& hv: h) {
        seen.push_back(hv.first + hv.second);
    }

    REQUIRE(seen.size() == 4);
    REQUIRE(seen[0] == "h1v1");
    REQUIRE(seen[1] == "h2v2");
    REQUIRE(seen[2] == "h3v3");
    REQUIRE(seen[3] == "h4v4");

    h.clear();
    REQUIRE(h.empty());
    REQUIRE(h.size() == 0); //NOLINT
}

TEST_CASE("Http - Headers initializer list constructor", "[http]")
{
    using MapHeaders = splitio::foundation::http::BasicHeaders<std::map>;
    MapHeaders h{{"h1", "v1"}, {"h2", "v2"}, {"h3", "v3"}, {"h4", "v4"}};
    REQUIRE(!h.empty());
    REQUIRE(h.size() == 4);

    REQUIRE(h.get("h1") == "v1");
    REQUIRE(h.get("h2") == "v2");
    REQUIRE(h.get("h3") == "v3");
    REQUIRE(h.get("h4") == "v4");

    std::vector<std::string> seen;
    for (const auto& hv: h) {
        seen.push_back(hv.first + hv.second);
    }

    REQUIRE(seen.size() == 4);
    REQUIRE(seen[0] == "h1v1");
    REQUIRE(seen[1] == "h2v2");
    REQUIRE(seen[2] == "h3v3");
    REQUIRE(seen[3] == "h4v4");

    std::stringstream ss;
    ss << h;
    auto as_str{ss.str()};
    REQUIRE(as_str == "{\n\th1: v1\n\th2: v2\n\th3: v3\n\th4: v4\n}");

    h.clear();
    REQUIRE(h.empty());
    REQUIRE(h.size() == 0); //NOLINT
}
