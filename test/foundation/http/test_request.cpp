#include <catch2/catch.hpp>

#include <splitio/foundation/http/request.hpp>

TEST_CASE("Http - Request basic usage", "[HTTP]")
{
    using splitio::foundation::http::Request;
    Request r{Request::Builder{}
        .with_verb(Request::Verb::Patch)
        .with_url("http://mal.do")
        .with_body("some body")
        .with_headers({{"h1", "v1"}, {"h2", "v2"}})
        .with_read_timeout(std::chrono::seconds{12})
        .build()};

    REQUIRE(r.verb() == Request::Verb::Patch);
    REQUIRE(r.body() == "some body");
    REQUIRE(r.url() == "http://mal.do");
    REQUIRE(r.headers().get("h1") == "v1");
    REQUIRE(r.headers().get("h2") == "v2");
    REQUIRE(r.read_timeout() == std::chrono::seconds{12});

    SECTION("Copy constructor")
    {
        auto r2 = r; // NOLINT
        REQUIRE(r2.verb() == Request::Verb::Patch);
        REQUIRE(r2.body() == "some body");
        REQUIRE(r2.url() == "http://mal.do");
        REQUIRE(r2.headers().get("h1") == "v1");
        REQUIRE(r2.headers().get("h2") == "v2");
        REQUIRE(r2.read_timeout() == std::chrono::seconds{12});
    }

    SECTION("Move constructor")
    {
        auto r2 = std::move(r);
        REQUIRE(r2.verb() == Request::Verb::Patch);
        REQUIRE(r2.body() == "some body");
        REQUIRE(r2.url() == "http://mal.do");
        REQUIRE(r2.headers().get("h1") == "v1");
        REQUIRE(r2.headers().get("h2") == "v2");
        REQUIRE(r2.read_timeout() == std::chrono::seconds{12});
    }

    SECTION("Move assignment")
    {
        Request r3{Request::Builder{}
            .with_verb(Request::Verb::Patch)
            .with_url("http://mal.do")
            .with_body("some body")
            .with_headers({{"h1", "v1"}, {"h2", "v2"}})
            .with_read_timeout(std::chrono::seconds{12})
            .build()};

        Request r4{Request::Builder{}
            .with_url("http://somewhere.else")
            .build()};

        r4 = std::move(r3);

        REQUIRE(r4.verb() == Request::Verb::Patch);
        REQUIRE(r4.body() == "some body");
        REQUIRE(r4.url() == "http://mal.do");
        REQUIRE(r4.headers().get("h1") == "v1");
        REQUIRE(r4.headers().get("h2") == "v2");
        REQUIRE(r4.read_timeout() == std::chrono::seconds{12});
    }

}
