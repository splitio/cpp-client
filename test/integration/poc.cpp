#include "splitio/foundation/http/request.hpp"
#include "splitio/foundation/http/response.hpp"
#include <chrono>
#include <iostream>
#include <splitio/test/util/server.hpp>
#include <thread>

    
int main() {
    using Server = splitio::test::util::StatelessHttpServer;
    Server server;

    using splitio::foundation::http::Request;
    using splitio::foundation::http::Response;
    using splitio::foundation::http::ResponseStatusLine;
    server.when(Request::Verb::Get, "/test", [](Request&& r) -> Response {
        std::cout << "LLEGUEEEE " << r.headers() << '\n';
        return Response{0, ResponseStatusLine{"HTTP/1.1", 200, "OK"}, "frulaaa", {{"caca", "caca2"}}};
    });

    std::thread server_thread{[&server]() { server.start(); }};
    std::cout << "Port: " << server.port() << '\n';

    std::this_thread::sleep_for(std::chrono::seconds{10});
    server.stop();
    server_thread.join();
}

