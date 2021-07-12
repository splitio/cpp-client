#include <memory>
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

struct MockApiClient
{
    using callback_t = Callback;
    using callback_arg_t = CallbackArg;

    Request::Id split_changes(const callback_t& cb, int64_t cn = -1, const Headers& = Headers{}) const
    {
        check_cn(cn);
        cb(make_result());
        return 0;
    }

    Headers expected_headers;
    std::function<void(int64_t)> check_cn;
    std::function<CallbackArg()> make_result;
};

TEST_CASE("Split fetcher - transport error", "[splitfetcher]") //NOLINT
{
    Logger logger{Options{LogLevel::Info, ""}};

    using MyFetcher = SplitFetcher<MockApiClient>;
    using FetcherCbArg = splitio::foundation::coreutil::Expected<SplitChangesDTO, ApiError>;

    auto m{std::make_shared<MockApiClient>()};
    m->make_result = [](){ return CallbackArg{ErrorCbArg{RequestError{0, Error::OutOfMemory}}}; };
    m->check_cn = [](int64_t cn) { REQUIRE(cn == 123); };

    MyFetcher fetcher{m, logger};
    int calls{};
    fetcher.fetch([&calls](FetcherCbArg&& changes_e) {
        ++calls;
        REQUIRE(!changes_e.has_result());
        auto& error{changes_e.error()};
        REQUIRE(error.type == ApiError::Type::Transport);
        auto as_transport_err{static_cast<Error>(error.code)};
        REQUIRE(as_transport_err == Error::OutOfMemory);
    }, 123);
    REQUIRE(calls == 1);
}

TEST_CASE("Split fetcher - http error", "[splitfetcher]") // NOLINT
{
    Logger logger{Options{LogLevel::Info, ""}};

    using MyFetcher = SplitFetcher<MockApiClient>;
    using FetcherCbArg = splitio::foundation::coreutil::Expected<SplitChangesDTO, ApiError>;

    auto m{std::make_shared<MockApiClient>()};
    m->make_result = [](){
        return CallbackArg{Response{0, {"HTTP/1.1", 404, "Not found"}, "", Headers{}}};
    };
    m->check_cn = [](int64_t cn) { REQUIRE(cn == 123); };

    MyFetcher fetcher{m, logger};
    int calls{};
    fetcher.fetch([&calls](FetcherCbArg&& changes_e) {
        ++calls;
        REQUIRE(!changes_e.has_result());
        auto& error{changes_e.error()};
        REQUIRE(error.type == ApiError::Type::HttpStatus);
        REQUIRE(error.code == 404);
    }, 123);
    REQUIRE(calls == 1);
}

TEST_CASE("Split fetcher - body json error", "[splitfetcher]") // NOLINT
{
    Logger logger{Options{LogLevel::Info, ""}};

    using MyFetcher = SplitFetcher<MockApiClient>;
    using FetcherCbArg = splitio::foundation::coreutil::Expected<SplitChangesDTO, ApiError>;

    auto m{std::make_shared<MockApiClient>()};
    m->make_result = [](){
        return CallbackArg{Response{0, {"HTTP/1.1", 200, "Ok"}, "{", Headers{}}};
    };
    m->check_cn = [](int64_t cn) { REQUIRE(cn == 123); };

    MyFetcher fetcher{m, logger};
    int calls{};
    fetcher.fetch([&calls](FetcherCbArg&& changes_e) {
        ++calls;
        REQUIRE(!changes_e.has_result());
        auto& error{changes_e.error()};
        REQUIRE(error.type == ApiError::Type::Parsing);
        auto as_ser_err{static_cast<JSONSerializer::Error>(error.code)};
        REQUIRE(as_ser_err == JSONSerializer::Error::JSONFormattingError);
    }, 123);
    REQUIRE(calls == 1);
}

TEST_CASE("Split fetcher - missing fields in payload", "[splitfetcher]") // NOLINT
{
    Logger logger{Options{LogLevel::Info, ""}};

    using MyFetcher = SplitFetcher<MockApiClient>;
    using FetcherCbArg = splitio::foundation::coreutil::Expected<SplitChangesDTO, ApiError>;

    auto m{std::make_shared<MockApiClient>()};
    m->make_result = [](){
        return CallbackArg{Response{0, {"HTTP/1.1", 200, "Ok"}, "{}", Headers{}}};
    };
    m->check_cn = [](int64_t cn) { REQUIRE(cn == 123); };

    MyFetcher fetcher{m, logger};
    int calls{};
    fetcher.fetch([&calls](FetcherCbArg&& changes_e) {
        ++calls;
        REQUIRE(!changes_e.has_result());
        auto& error{changes_e.error()};
        REQUIRE(error.type == ApiError::Type::Parsing);
        auto as_ser_err{static_cast<JSONSerializer::Error>(error.code)};
        REQUIRE(as_ser_err == JSONSerializer::Error::DeserializationError);
    }, 123);
    REQUIRE(calls == 1);
}

TEST_CASE("Split fetcher - single result ok", "[splitfetcher]") //NOLINT
{
    Logger logger{Options{LogLevel::Info, ""}};

    using MyFetcher = SplitFetcher<MockApiClient>;
    using FetcherCbArg = splitio::foundation::coreutil::Expected<SplitChangesDTO, ApiError>;

    auto m{std::make_shared<MockApiClient>()};
    m->make_result = [](){
        return CallbackArg{Response{
            0,
            {"HTTP/1.1", 200, "Ok"},
            R"({"since": 123, "till": 123, "splits": []})", Headers{}}};
    };
    m->check_cn = [](int64_t cn) { REQUIRE(cn == 123); };

    MyFetcher fetcher{m, logger};
    int calls{};
    fetcher.fetch([&calls](FetcherCbArg&& changes_e) {
        ++calls;
        REQUIRE(changes_e.has_result());
        auto& dto{changes_e.result()};
        REQUIRE(dto.since() == 123);
        REQUIRE(dto.till() == 123);
        REQUIRE(dto.splits().empty());
    }, 123);
    REQUIRE(calls == 1);
}


TEST_CASE("Split fetcher - greedy fetchs", "[splitfetcher]") //NOLINT
{
    Logger logger{Options{LogLevel::Info, ""}};

    using MyFetcher = SplitFetcher<MockApiClient>;
    using FetcherCbArg = splitio::foundation::coreutil::Expected<SplitChangesDTO, ApiError>;

    auto m{std::make_shared<MockApiClient>()};
    int result{};
    m->make_result = [&result](){
        ++result;
        if (result == 1) {
            return CallbackArg{Response{
                0,
                {"HTTP/1.1", 200, "Ok"},
                R"({"since": 123, "till": 456, "splits": []})", Headers{}}};
        }
        return CallbackArg{Response{
            0,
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
    fetcher.fetch([&calls](FetcherCbArg&& changes_e) { //NOLINT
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
        }
    }, 123);
    REQUIRE(calls == 2);
}
