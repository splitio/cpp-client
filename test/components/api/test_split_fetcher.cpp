#include <memory>
#include <splitio/foundation/coreutil/awaiter.hpp>
#include <splitio/foundation/coreutil/tguard.hpp>
#include <splitio/foundation/logging/logging.hpp>
#include <splitio/foundation/logging/options.hpp>
#include <splitio/foundation/http/client.hpp>
#include <splitio/foundation/mpspp_curl/session.hpp>
#include <splitio/foundation/mpspp/loop.hpp>
#include <splitio/components/api/client.hpp>
#include <splitio/components/api/dtos/split_changes.hpp>
#include <splitio/components/api/splits.hpp>

#include <catch2/catch.hpp>

#include <thread>
#include <chrono>

using splitio::foundation::logging::Logger;
using splitio::foundation::logging::Options;
using splitio::foundation::logging::LogLevel;
using splitio::foundation::http::Callback;
using splitio::foundation::http::Request;
using splitio::foundation::http::Response;
using splitio::foundation::http::RequestError;
using splitio::foundation::http::Error;
using splitio::foundation::http::Headers;
using splitio::foundation::http::CallbackArg;
using ErrorCbArg = splitio::foundation::coreutil::Unexpected<RequestError>;
using JSONSerializer = splitio::foundation::serialization::json::Serializer;
using splitio::components::api::SplitFetcher;
using splitio::components::api::detail::ApiError;
using splitio::components::api::dtos::SplitChangesDTO;
using splitio::foundation::coreutil::Awaiter;


struct MockApiClient
{
    using callback_t = Callback;
    using callback_arg_t = CallbackArg;

    //MockApiClient() : awaiter{false} {}
    MockApiClient() = default;

    Request::Id split_changes(const callback_t& cb, int64_t cn = -1, const Headers& = Headers{}) const
    {
        check_cn(cn);
        auto z{x};
        std::thread t{[this, z, cb]() {
            std::this_thread::sleep_for(std::chrono::milliseconds{100});
            cb(make_result(z));
        }};
        t.detach();
        return x++;
    }

    Headers expected_headers;
    std::function<void(int64_t)> check_cn;
    std::function<CallbackArg(Request::Id)> make_result;
    mutable Request::Id x{};
};

TEST_CASE("SplitFetcher.transport_error", "[splitfetcher]") //NOLINT
{
    Logger logger{Options{LogLevel::Info, ""}};

    using MyFetcher = SplitFetcher<MockApiClient>;
    using FetcherCbArg = splitio::foundation::coreutil::Expected<SplitChangesDTO, ApiError>;

    Awaiter awaiter{false};
    auto m{std::make_shared<MockApiClient>()};
    m->make_result = [](Request::Id id){ return CallbackArg{ErrorCbArg{RequestError{id, Error::OutOfMemory}}}; };
    m->check_cn = [](int64_t cn) { REQUIRE(cn == 123); };

    MyFetcher fetcher{m, logger};
    std::atomic_int64_t calls{};
    fetcher.fetch([&calls, &awaiter](FetcherCbArg&& changes_e) {
        calls++;
        REQUIRE(!changes_e.has_result());
        auto& error{changes_e.error()};
        REQUIRE(error.type == ApiError::Type::Transport);
        auto as_transport_err{static_cast<Error>(error.code)};
        REQUIRE(as_transport_err == Error::OutOfMemory);
        awaiter.set();
    }, 123);
    awaiter.wait();
    REQUIRE(calls.load() == 1);
}

TEST_CASE("SplitFetcher.http_error", "[splitfetcher]") // NOLINT
{
    Logger logger{Options{LogLevel::Info, ""}};

    using MyFetcher = SplitFetcher<MockApiClient>;
    using FetcherCbArg = splitio::foundation::coreutil::Expected<SplitChangesDTO, ApiError>;

    Awaiter awaiter{false};
    auto m{std::make_shared<MockApiClient>()};
    m->make_result = [](Request::Id id){
        return CallbackArg{Response{id, {"HTTP/1.1", 404, "Not found"}, "", Headers{}}};
    };
    m->check_cn = [](int64_t cn) { REQUIRE(cn == 123); };

    MyFetcher fetcher{m, logger};
    int calls{};
    fetcher.fetch([&calls, &awaiter](FetcherCbArg&& changes_e) {
        ++calls;
        REQUIRE(!changes_e.has_result());
        auto& error{changes_e.error()};
        REQUIRE(error.type == ApiError::Type::HttpStatus);
        REQUIRE(error.code == 404);
        awaiter.set();
    }, 123);
    awaiter.wait();
    REQUIRE(calls == 1);
}
 
TEST_CASE("SplitFetcher.json_body_error", "[splitfetcher]") // NOLINT
{
    Logger logger{Options{LogLevel::Info, ""}};

    using MyFetcher = SplitFetcher<MockApiClient>;
    using FetcherCbArg = splitio::foundation::coreutil::Expected<SplitChangesDTO, ApiError>;

    Awaiter awaiter{false};

    auto m{std::make_shared<MockApiClient>()};
    m->make_result = [](Request::Id id){
        return CallbackArg{Response{id, {"HTTP/1.1", 200, "Ok"}, "{", Headers{}}};
    };
    m->check_cn = [](int64_t cn) { REQUIRE(cn == 123); };

    MyFetcher fetcher{m, logger};
    int calls{};
    fetcher.fetch([&calls, &awaiter](FetcherCbArg&& changes_e) {
        ++calls;
        REQUIRE(!changes_e.has_result());
        auto& error{changes_e.error()};
        REQUIRE(error.type == ApiError::Type::Parsing);
        auto as_ser_err{static_cast<JSONSerializer::Error>(error.code)};
        REQUIRE(as_ser_err == JSONSerializer::Error::JSONFormattingError);
        awaiter.set();
    }, 123);
    awaiter.wait();
    REQUIRE(calls == 1);
}

TEST_CASE("SplitFetcher.missing_fields", "[splitfetcher]") // NOLINT
{
    Logger logger{Options{LogLevel::Info, ""}};

    using MyFetcher = SplitFetcher<MockApiClient>;
    using FetcherCbArg = splitio::foundation::coreutil::Expected<SplitChangesDTO, ApiError>;

    Awaiter awaiter{false};

    auto m{std::make_shared<MockApiClient>()};
    m->make_result = [](Request::Id id){
        return CallbackArg{Response{id, {"HTTP/1.1", 200, "Ok"}, "{}", Headers{}}};
    };
    m->check_cn = [](int64_t cn) { REQUIRE(cn == 123); };

    MyFetcher fetcher{m, logger};
    int calls{};
    fetcher.fetch([&calls, &awaiter](FetcherCbArg&& changes_e) {
        ++calls;
        REQUIRE(!changes_e.has_result());
        auto& error{changes_e.error()};
        REQUIRE(error.type == ApiError::Type::Parsing);
        auto as_ser_err{static_cast<JSONSerializer::Error>(error.code)};
        REQUIRE(as_ser_err == JSONSerializer::Error::DeserializationError);
        awaiter.set();
    }, 123);
    awaiter.wait();
    REQUIRE(calls == 1);
}

TEST_CASE("SplitFetcher.single_result_ok", "[splitfetcher]") //NOLINT
{
    Logger logger{Options{LogLevel::Info, ""}};

    using MyFetcher = SplitFetcher<MockApiClient>;
    using FetcherCbArg = splitio::foundation::coreutil::Expected<SplitChangesDTO, ApiError>;

    Awaiter awaiter{false};

    auto m{std::make_shared<MockApiClient>()};
    m->make_result = [](Request::Id id){
        return CallbackArg{Response{
            id,
            {"HTTP/1.1", 200, "Ok"},
            R"({"since": 123, "till": 123, "splits": []})", Headers{}}};
    };
    m->check_cn = [](int64_t cn) { REQUIRE(cn == 123); };

    MyFetcher fetcher{m, logger};
    int calls{};
    fetcher.fetch([&calls, &awaiter](FetcherCbArg&& changes_e) {
        ++calls;
        REQUIRE(changes_e.has_result());
        auto& dto{changes_e.result()};
        REQUIRE(dto.since() == 123);
        REQUIRE(dto.till() == 123);
        REQUIRE(dto.splits().empty());
        awaiter.set();
    }, 123);
    awaiter.wait();
    REQUIRE(calls == 1);
}


TEST_CASE("SplitFetcher.greedy_fetches", "[splitfetcher]") //NOLINT
{
    Logger logger{Options{LogLevel::Info, ""}};

    using MyFetcher = SplitFetcher<MockApiClient>;
    using FetcherCbArg = splitio::foundation::coreutil::Expected<SplitChangesDTO, ApiError>;

    Awaiter awaiter{false};

    auto m{std::make_shared<MockApiClient>()};
    int result{};
    m->make_result = [&result](Request::Id id){
        ++result;
        if (result == 1) {
            return CallbackArg{Response{
                id,
                {"HTTP/1.1", 200, "Ok"},
                R"({"since": 123, "till": 456, "splits": []})", Headers{}}};
        }
        return CallbackArg{Response{
            id,
            {"HTTP/1.1", 200, "Ok"},
            R"({"since": 456, "till": 456, "splits": []})", Headers{}}};
    };
    m->check_cn = [&result](int64_t cn) {
        if (result == 0) {
            REQUIRE(cn == 123);
        } else {
            REQUIRE(cn == 456);
        }
    };

    MyFetcher fetcher{m, logger};
    int calls{};
    fetcher.fetch([&calls, &awaiter](FetcherCbArg&& changes_e) { //NOLINT
        ++calls;
        if (calls == 1) {
            REQUIRE(changes_e.has_result());
            auto& dto{changes_e.result()};
            REQUIRE(dto.since() == 123);
            REQUIRE(dto.till() == 456);
            REQUIRE(dto.splits().empty());
        } else {
            REQUIRE(changes_e.has_result());
            auto& dto{changes_e.result()};
            REQUIRE(dto.since() == 456);
            REQUIRE(dto.till() == 456);
            REQUIRE(dto.splits().empty());
            awaiter.set();
        }
    }, 123);
    awaiter.wait();
    REQUIRE(calls == 2);
}
