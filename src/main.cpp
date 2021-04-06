#include <map>
#include <memory>
#include <thread>

#include <splitio/foundation/coreutil/expected.hpp>
#include <splitio/foundation/mpspp/loop.hpp>
#include <splitio/foundation/mpspp_curl/session.hpp>
#include <splitio/foundation/logging/logging.hpp>
#include <splitio/foundation/logging/options.hpp>

using splitio::foundation::logging::Logger;
using splitio::foundation::coreutil::Expected;
using splitio::foundation::mpspp::EventLoop;
using splitio::foundation::mpspp_curl::Session;
using splitio::foundation::http::Request;
using splitio::foundation::http::Response;
using splitio::foundation::http::HttpError;
using splitio::foundation::http::Headers;


int main(int, const char**) // NOLINT
{
    Logger logger(splitio::foundation::logging::Options{splitio::foundation::logging::LogLevel::Info});
    const auto loop{std::make_shared<EventLoop>(logger)};
    const auto session{Session::make(loop, logger)};

    std::thread loop_thread{[loop]() { loop->start(); }};

    session->add_transfer(Request::Builder{}
        .with_url("http://localhost:8888/endpoint")
        .with_headers(Headers{{"Authorization", "Bearer a123"}})
        .with_body(R"({"prop1": "some_value"})")
        .build(),
        [&logger](const Expected<Response, HttpError>& result) {
            const auto ok{result.has_result()};
            if (ok) {
                SPLITIO_LOG_INFO(logger, "status code: {}", result.result().status_code()); // NOLINT
                SPLITIO_LOG_INFO(logger, "body: {}", result.result().body()); // NOLINT
            } else {
                SPLITIO_LOG_ERROR(logger, "failure code: {}", result.error()); // NOLINT
            }
    });

    loop_thread.join();
}
