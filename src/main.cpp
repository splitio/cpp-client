#include "splitio/foundation/coreutil/tguard.hpp"
#include "splitio/foundation/http/callback.hpp"
#include "splitio/foundation/sse/sse.hpp"
#include "splitio/foundation/sse/callbacks.hpp"
#include <chrono>
#include <iostream>
#include <sstream>
#include <map>
#include <memory>
#include <thread>

#include <splitio/foundation/coreutil/expected.hpp>
#include <splitio/foundation/coreutil/threadpool.hpp>
#include <splitio/foundation/mpspp/loop.hpp>
#include <splitio/foundation/mpspp_curl/session.hpp>
#include <splitio/foundation/logging/logging.hpp>
#include <splitio/foundation/logging/options.hpp>

// using splitio::foundation::logging::Logger;
// using splitio::foundation::coreutil::Expected;
// using splitio::foundation::mpspp::EventLoop;
// using splitio::foundation::mpspp_curl::Session;
// using splitio::foundation::http::Request;
// using splitio::foundation::http::Response;
// using splitio::foundation::http::Error;
using splitio::foundation::http::Headers;
// using splitio::foundation::sse::Event;
// using splitio::foundation::sse::Error;


int main(int, const char**) // NOLINT
{
    /*
    Logger logger(splitio::foundation::logging::Options{splitio::foundation::logging::LogLevel::Info});
    const auto loop{std::make_shared<EventLoop>(logger)};
    const auto session{Session::make(loop, logger)};

    std::thread loop_thread{[loop]() { loop->start(); }};

    session->add_transfer(Request::Builder{}
        .with_url("http://localhost:8888/endpoint")
        .with_headers(Headers{{"Authorization", "Bearer a123"}})
        .with_body(R"({"prop1": "some_value"})")
        .build(),
        [&logger](const Expected<Response, Error>& result) {
            const auto ok{result.has_result()};
            if (ok) {
                SPLITIO_LOG_INFO(logger, "status code: {}", result.result().status_line().reason()); // NOLINT
                SPLITIO_LOG_INFO(logger, "headers: {}", result.result().headers()); // NOLINT
                SPLITIO_LOG_INFO(logger, "body: {}", result.result().body()); // NOLINT
            } else {
                SPLITIO_LOG_ERROR(logger, "failure code: {}", result.error()); // NOLINT
            }
    });
*/

/*
    const std::string apitoken{""};
    session->add_transfer(Request::Builder{}
        .with_verb(Request::Verb::Get)
        .with_url("https://auth.split-stage.io/api/auth")
        .with_headers(Headers{{"Authorization","Bearer " + apitoken}})
        .build(),
        [&logger](const Expected<Response, Error>& result) {
            SPLITIO_LOG_INFO(logger, result.result().body()); // NOLINT
        });

    splitio::foundation::coreutil::ThreadPool<> executor{1};

    const std::string token;

//    const std::string base_url{"https://streaming.split.io/event-stream"};
    const std::string base_url{"http://localhost:8888/sse"};
    const std::string channels{"NzM2MDI5Mzc0_MTgyNTg1MTgwNg==_splits,NzM2MDI5Mzc0_MTgyNTg1MTgwNg==_segments,[?occupancy=metrics.publishers]control_pri,[?occupancy=metrics.publishers]control_sec"};
    const std::string qs{"?v=1.1&accessToken=" + token + "&channels=" + channels};

    auto id{session->add_streaming_transfer(
        Request::Builder{}
        .is_streaming(true)
        .with_url(base_url + qs)
        .with_headers({{"Accept", "text/event-stream"}})
        .with_read_timeout(std::chrono::seconds{70})
        .build(),
        [&logger, &executor](const Expected<Event, Error>& result) {
            if (result.has_result()) {
                const auto& event{result.result()};
                executor.submit([&logger, event]() {
                    SPLITIO_LOG_INFO(logger, "Event received: {}\n", event); // NOLINT
                });
            } else {
                const auto err{result.error()};
                executor.submit([&logger, err]() {
                    SPLITIO_LOG_INFO(logger, "Event parsing error: {}", err); // NOLINT
                });
            }
        },
        [&logger](splitio::foundation::sse::ConnectionEndReason reason) {
            SPLITIO_LOG_INFO(logger, "SSE Connection ended with reason: {}", reason); // NOLINT
        })};


    std::thread canceller{[session, id]() {
        std::this_thread::sleep_for(std::chrono::seconds{3});
        session->cancel_transfer(id);
    }};

    std::this_thread::sleep_for(std::chrono::seconds{5});
    executor.join();
    executor.join();
    executor.join();
    std::cout << "executor finished\n";

    loop_thread.join();

    */

    {

        splitio::foundation::coreutil::ThreadPool<> tp{5};

        std::array<bool, 10> updated;
        std::mutex update_guard;
        updated.fill(false);
        for (size_t i{0}; i < updated.size(); i++) {
            tp.submit([&updated, &update_guard, i]() {
                std::this_thread::sleep_for(std::chrono::seconds{1});
                {
                    std::lock_guard<std::mutex> l{update_guard};
                    updated[i] = true;
                }
            });
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{1500});
        {
            std::lock_guard<std::mutex> l{update_guard};
            std::cout << std::boolalpha << updated[4] << '\n';
        }

        tp.join();
        {
            std::lock_guard<std::mutex> l{update_guard};
            std::cout << std::boolalpha << updated[9] << '\n';
        }
    }

    {
        splitio::foundation::coreutil::ThreadPool<splitio::foundation::coreutil::policies::DetachOnDestruct> tp{1};
        for (size_t i{0}; i < 10; i++) {
            tp.submit([]() { std::this_thread::sleep_for(std::chrono::seconds{1}); });
        }
    }

    {
        splitio::foundation::coreutil::ThreadPool<splitio::foundation::coreutil::policies::JoinOnDestruct> tp{1};
        for (size_t i{0}; i < 10; i++) {
            tp.submit([]() { std::this_thread::sleep_for(std::chrono::seconds{1}); });
        }
    }


}
