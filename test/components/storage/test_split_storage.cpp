#include <catch2/catch.hpp>

#include <iterator>
#include <splitio/components/storage/inmemory/split.hpp>

#include <splitio/components/models/condition.hpp>
#include <splitio/components/models/matchers.hpp>
#include <splitio/components/storage/split.hpp>

#include <splitio/foundation/backports/memory.hpp>
#include <memory>

TEST_CASE("split storage - initial status", "[storage/inemmory/splits]")
{
    using splitio::components::storage::InMemorySplitStorage;
    InMemorySplitStorage ss;

    REQUIRE(ss.all().empty());
    REQUIRE(ss.change_number() == -1);
    REQUIRE(!ss.get("some_nonexistant_split"));

    std::vector<std::string> nonexistant_splits_names{"n1", "n2", "n3"};
    REQUIRE(ss.get_many(nonexistant_splits_names.begin(), nonexistant_splits_names.end()).empty());

    REQUIRE(ss.get_names().empty());
    REQUIRE(ss.get_segment_names().empty());
    REQUIRE(!ss.traffic_type_exists("user"));
}

TEST_CASE("split storage - basic usage", "[storage/inemmory/splits]")
{
    using splitio::foundation::backports::make_unique;

    using splitio::components::storage::SplitStorage;
    using splitio::components::storage::InMemorySplitStorage;
    using splitio::components::models::Split;
    using splitio::components::models::Condition;
    using splitio::components::models::Matcher;
    using splitio::components::models::AllKeysMatcher;
    using splitio::components::models::InSegmentMatcher;

    InMemorySplitStorage ss;

    // Create a list of 2 splits and add them
    std::vector<SplitStorage::split_ptr_t> split_list;
    std::unique_ptr<Matcher> s1matchers[]{make_unique<AllKeysMatcher>(Matcher::Type::AllKeys, false, "age")}; //NOLINT
    Condition s1conds[]{{ //NOLINT
            Condition::Type::Whitelist, Condition::Combiner::And, "some_label",
            Condition::matchers_t(std::make_move_iterator(std::begin(s1matchers)), std::make_move_iterator(std::end(s1matchers))),
            Condition::partitions_t{{"on", 100}, {"off", 0}}
    }};
    split_list.emplace_back(std::make_shared<Split>("split1", 123, "user", Split::Status::Active, false, "off",
        Split::BucketingAlgorithm::Murmur, 456, 25, 789, Split::configs_t{{"on", "sarasa"}},
        Split::conditions_t{std::make_move_iterator(std::begin(s1conds)), std::make_move_iterator(std::end(s1conds))}));

    std::unique_ptr<Matcher> s2matchers[]{make_unique<InSegmentMatcher>(Matcher::Type::InSegment, false, "age", "some_segment")}; //NOLINT
    Condition s2conds[]{{ //NOLINT
        Condition::Type::Whitelist, Condition::Combiner::And, "some_label",
        Condition::matchers_t{std::make_move_iterator(std::begin(s2matchers)), std::make_move_iterator(std::end(s2matchers))},
        Condition::partitions_t{{"on", 100}, {"off", 0}}
    }};
    split_list.emplace_back(std::make_shared<Split>("split2", 123, "account", Split::Status::Active, false, "off",
        Split::BucketingAlgorithm::Murmur, 456, 25, 789, Split::configs_t{{"on", "sarasa"}},
        Split::conditions_t{std::make_move_iterator(std::begin(s2conds)), std::make_move_iterator(std::end(s2conds))}));
    ss.update_from_ptrs(split_list.begin(), split_list.end(), split_list.end(), split_list.end(), 10);

    REQUIRE(ss.change_number() == 10);

    auto split1{ss.get("split1")};
    REQUIRE(split1);
    REQUIRE(split1->name() == "split1");

    auto names{ss.get_names()};
    REQUIRE(std::set<std::string>(names.begin(), names.end()) == std::set<std::string>{"split1", "split2"});

    REQUIRE(ss.get_segment_names() == std::vector<std::string>{"some_segment"});
    REQUIRE(ss.traffic_type_exists("user"));
    REQUIRE(ss.traffic_type_exists("account"));
    REQUIRE(!ss.traffic_type_exists("some_other_tt"));

    std::vector<std::string> many_names{"split1", "split2", "split3"};
    auto many{ss.get_many(many_names.begin(), many_names.end())};
    REQUIRE(many.size() == 2);
    REQUIRE(many.find("split1") != many.end());
    REQUIRE(many.find("split2") != many.end());
    REQUIRE(many.find("split3") == many.end());

    auto all{ss.all()};
    REQUIRE(all.size() == 2);
    std::set<std::string> found;
    for (const auto& split : all) { found.insert(split->name()); }
    REQUIRE(found.find("split1") != found.end());
    REQUIRE(found.find("split2") != found.end());
   
    std::vector<SplitStorage::split_ptr_t> new_split_list;
    std::unique_ptr<Matcher> s2matchers_b[]{make_unique<InSegmentMatcher>(Matcher::Type::InSegment, false, "age", "some_segment")}; //NOLINT
    Condition s2conds_b[]{{ //NOLINT
        Condition::Type::Whitelist, Condition::Combiner::And, "some_label",
        Condition::matchers_t{std::make_move_iterator(std::begin(s2matchers_b)), std::make_move_iterator(std::end(s2matchers_b))},
        Condition::partitions_t{{"on", 100}, {"off", 0}}
    }};
    new_split_list.emplace_back(std::make_shared<Split>("split2", 123, "account", Split::Status::Archived, false, "off",
        Split::BucketingAlgorithm::Murmur, 456, 25, 789, Split::configs_t{{"on", "sarasa"}},
        Split::conditions_t{std::make_move_iterator(std::begin(s2conds_b)), std::make_move_iterator(std::end(s2conds_b))}));
    ss.update_from_ptrs(split_list.begin(), split_list.end(), split_list.end(), split_list.end(), 10);

    ss.update_from_ptrs(new_split_list.end(), new_split_list.end(), new_split_list.begin(), new_split_list.end(), 20);
    REQUIRE(ss.change_number() == 20);
    REQUIRE(ss.get("split1"));
    REQUIRE(!ss.get("split2"));
    REQUIRE(ss.get_names() == std::vector<std::string>{"split1"});
    REQUIRE(ss.get_segment_names().empty());
    REQUIRE(ss.traffic_type_exists("user"));
    REQUIRE(!ss.traffic_type_exists("account"));

    many = ss.get_many(many_names.begin(), many_names.end());
    REQUIRE(many.size() == 1);
    REQUIRE(many.find("split1") != many.end());
    REQUIRE(many.find("split2") == many.end());
    REQUIRE(many.find("split3") == many.end());

    all = ss.all();
    REQUIRE(all.size() == 1);
    found.clear();
    for (const auto& split : all) { found.insert(split->name()); }
    REQUIRE(found.find("split1") != found.end());
    REQUIRE(found.find("split2") == found.end());
}
