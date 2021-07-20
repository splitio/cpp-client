#include "splitio/components/api/common.hpp"
#include "splitio/components/models/split.hpp"
#include "splitio/foundation/coreutil/expected.hpp"
#include <memory>
#include <catch2/catch.hpp>

#include <splitio/foundation/logging/logging.hpp>
#include <splitio/foundation/logging/options.hpp>
#include <splitio/components/storage/inmemory/split.hpp>
#include <splitio/components/storage/split.hpp>
#include <splitio/components/synchronizer/splits.hpp>

using splitio::components::synchronizer::SplitSynchronizer;
using splitio::components::storage::SplitStorage;
using splitio::components::storage::InMemorySplitStorage;
using splitio::components::api::dtos::SplitChangesDTO;
using splitio::components::models::Split;
using splitio::components::api::detail::ApiError;
using CBArg = splitio::foundation::coreutil::Expected<SplitChangesDTO, ApiError>;
using CBAErr = splitio::foundation::coreutil::Unexpected<ApiError>;


struct MockSplitFetcher
{
    template<typename Callable>
    void fetch(Callable callable, int64_t cn, int64_t target_cn = -1) //NOLINT
    {
        ++calls_;

        switch(calls_) {
        case 1:
            {
                REQUIRE(cn == -1);
                REQUIRE(target_cn == 123);
                std::vector<Split> v;
                v.push_back(Split{"s1", 1, "user", Split::Status::Active, true, "on", Split::BucketingAlgorithm::Murmur,
                        2, 3, 4, Split::configs_t{}, Split::conditions_t{}});
                v.push_back(Split{"s2", 1, "user", Split::Status::Active, true, "on", Split::BucketingAlgorithm::Murmur,
                        2, 3, 4, Split::configs_t{}, Split::conditions_t{}});

                callable(CBArg{SplitChangesDTO{std::move(v), -1, 123}});
                callable(CBArg{SplitChangesDTO{std::vector<Split>{}, 123, 123}});
            }
            break;
        case 2:
            {
                REQUIRE(cn == 123);
                REQUIRE(target_cn == 456);
                std::vector<Split> v;
                v.push_back(Split{"s1", 1, "user", Split::Status::Archived, true, "on", Split::BucketingAlgorithm::Murmur,
                        2, 3, 4, Split::configs_t{}, Split::conditions_t{}});
                v.push_back(Split{"s3", 1, "user", Split::Status::Active, true, "on", Split::BucketingAlgorithm::Murmur,
                        2, 3, 4, Split::configs_t{}, Split::conditions_t{}});
                callable(CBArg{SplitChangesDTO{std::move(v), 123, 456}});
                callable(CBArg{SplitChangesDTO{std::vector<Split>{}, 456, 456}});
            }
            break;
        }
    }
    static int calls_;
};

int MockSplitFetcher::calls_ = 0;

TEST_CASE("split syncrhonizer", "[synchronizer]") //NOLINT
{
    using Logger = splitio::foundation::logging::Logger;
    using LoggerOpts = splitio::foundation::logging::Options;
    using StoragePointer = std::shared_ptr<SplitStorage>;

    Logger logger{LoggerOpts{}};
    StoragePointer p{std::make_shared<InMemorySplitStorage>()};

    REQUIRE(p->change_number() == -1);

    SplitSynchronizer<MockSplitFetcher, SplitStorage> sync{p, MockSplitFetcher{}, logger};

    int after_calls{};
    sync.run(123, [&after_calls](bool success) {
        REQUIRE(success);
        ++after_calls;
    });
    REQUIRE(after_calls == 1);
    REQUIRE(MockSplitFetcher::calls_ == 1);
    REQUIRE(p->change_number() == 123);

    auto s1{p->get("s1")};
    REQUIRE(s1);
    REQUIRE(s1->name() == "s1");

    auto s2{p->get("s2")};
    REQUIRE(s2);
    REQUIRE(s2->name() == "s2");

    sync.run(456, [&after_calls](bool success) {
        REQUIRE(success);
        ++after_calls;
    });
    REQUIRE(after_calls == 2);
    REQUIRE(MockSplitFetcher::calls_ == 2);
    REQUIRE(p->change_number() == 456);

    auto new_s1{p->get("s1")};
    REQUIRE(!new_s1); // s1 should have been deleted now
    REQUIRE(s1); // while no lo longer present in storage, previous ref of s1 is still valid :)
    REQUIRE(s1->name() == "s1");

    s2 = p->get("s2");
    REQUIRE(s2);
    REQUIRE(s2->name() == "s2");

    auto s3{p->get("s3")};
    REQUIRE(s3);
    REQUIRE(s3->name() == "s3");
}

struct MockFailingSplitFetcher
{
    template<typename Callable>
    void fetch(Callable callable, int64_t cn, int64_t target_cn = -1) //NOLINT
    {
        (void)target_cn;
        (void)cn;
        ++calls_;
        callable(CBAErr{ApiError{ApiError::Type::HttpStatus, 500}});
    }
    static int calls_;
};

int MockFailingSplitFetcher::calls_ = 0;


TEST_CASE("split syncrhonizer fails", "[synchronizer]") //NOLINT
{
    using Logger = splitio::foundation::logging::Logger;
    using LoggerOpts = splitio::foundation::logging::Options;
    using StoragePointer = std::shared_ptr<SplitStorage>;

    Logger logger{LoggerOpts{}};
    StoragePointer p{std::make_shared<InMemorySplitStorage>()};
    REQUIRE(p->change_number() == -1);

    SplitSynchronizer<MockFailingSplitFetcher, SplitStorage> sync{p, MockFailingSplitFetcher{}, logger};

    int after_calls{};
    sync.run(123, [&after_calls](bool success) {
        REQUIRE(!success);
        ++after_calls;
    });
    REQUIRE(after_calls == 1);
    REQUIRE(MockFailingSplitFetcher::calls_ == 1);
    REQUIRE(p->change_number() == -1);
}
