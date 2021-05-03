#include <iostream>
#include <catch2/catch.hpp>
#include <splitio/test/util/server.hpp>

TEST_CASE("HttpServer::Basic usage", "[TestServer]") {
    splitio::test::util::StatelessHttpServer server;
    server.start();
    std::cout << "Port: " << server.port() << '\n';
    while(true);
}

