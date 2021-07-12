#include <catch2/catch.hpp>

#include <splitio/foundation/http/response.hpp>

TEST_CASE("Http - Response status line", "[HTTP]")
{
    using splitio::foundation::http::ResponseStatusLine;

    SECTION("Construct by arguments")
    {
        ResponseStatusLine by_args{"HTTP/1.1", 200, "Ok"};
        REQUIRE(by_args.protocol() == "HTTP/1.1");
        REQUIRE(by_args.status() == 200);
        REQUIRE(by_args.reason() == "Ok");
    }

    SECTION("Construct by parser ok")
    {
        auto p1{ResponseStatusLine::from_string("HTTP/1.1 200 Ok\r\n")};
        REQUIRE(p1.has_result());
        REQUIRE(p1.result().protocol() == "HTTP/1.1");
        REQUIRE(p1.result().status() == 200);
        REQUIRE(p1.result().reason() == "Ok");
    }

    SECTION("Construct by parser invalid")
    {
        auto p2{ResponseStatusLine::from_string("HTTP/1.1 Ok")};
        REQUIRE(!p2.has_result());
        REQUIRE(p2.error() == ResponseStatusLine::ConstructionError::BadStatusLine);
        auto p3{ResponseStatusLine::from_string("HTTP/1.1")};
        REQUIRE(!p3.has_result());
        REQUIRE(p3.error() == ResponseStatusLine::ConstructionError::BadStatusLine);
        auto p4{ResponseStatusLine::from_string("HTTP/1.1 20k2 Ok")};
        REQUIRE(!p4.has_result());
        REQUIRE(p4.error() == ResponseStatusLine::ConstructionError::BadStatusLine);
    }

    SECTION("Copy constructor")
    {
        ResponseStatusLine r1{"HTTP/1.1", 200, "Ok"};
        auto r2{r1}; // NOLINT(performance-unnecessary-copy-initialization)
        REQUIRE(r2.protocol() == r1.protocol());
        REQUIRE(r2.status() == r1.status());
        REQUIRE(r2.reason() == r1.reason());
    }

    SECTION("Move constructor")
    {
        ResponseStatusLine r1{"HTTP/1.1", 200, "Ok"};
        auto r2{std::move(r1)};
        REQUIRE(r2.protocol() == "HTTP/1.1");
        REQUIRE(r2.status() == 200);
        REQUIRE(r2.reason() == "Ok");
    }
}

TEST_CASE("Http - Response construction", "[HTTP]")
{
    using splitio::foundation::http::ResponseStatusLine;
    using splitio::foundation::http::Response;

    Response r{0, ResponseStatusLine{"PROT", 123, "some reason"}, "some body", {{"h1", "v1"}, {"h2", "v2"}}};
    REQUIRE(r.status_line().protocol() == "PROT");
    REQUIRE(r.status_line().status() == 123);
    REQUIRE(r.status_line().reason() == "some reason");
    REQUIRE(r.body() == "some body");
    REQUIRE(r.headers().get("h1") == "v1");
    REQUIRE(r.headers().get("h2") == "v2");

    SECTION("Copy construction")
    {
        auto r2{r}; // NOLINT(performance-unnecessary-copy-initialization)
        REQUIRE(r2.status_line().protocol() == "PROT");
        REQUIRE(r2.status_line().status() == 123);
        REQUIRE(r2.status_line().reason() == "some reason");
        REQUIRE(r2.body() == "some body");
        REQUIRE(r2.headers().get("h1") == "v1");
        REQUIRE(r2.headers().get("h2") == "v2");
    }

    SECTION("Move construction")
    {
        auto r3{std::move(r)}; // NOLINT(performance-unnecessary-copy-initialization)
        REQUIRE(r3.status_line().protocol() == "PROT");
        REQUIRE(r3.status_line().status() == 123);
        REQUIRE(r3.status_line().reason() == "some reason");
        REQUIRE(r3.body() == "some body");
        REQUIRE(r3.headers().get("h1") == "v1");
        REQUIRE(r3.headers().get("h2") == "v2");
    }
}
