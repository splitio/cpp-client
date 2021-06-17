#include <catch2/catch.hpp>

#include <regex>
#include <splitio/components/models/matchers.hpp>
#include <splitio/components/models/partition.hpp>
#include <splitio/components/api/dtos/condition.hpp>
#include <splitio/components/api/dtos/partition.hpp>
#include <splitio/components/api/dtos/split.hpp>
#include <splitio/components/api/dtos/split_changes.hpp>
#include <splitio/components/api/dtos/matchers.hpp>
#include <splitio/foundation/serialization/json.hpp>
#include <splitio/foundation/serialization/common.hpp>

#include <algorithm>

TEST_CASE("partition deserialization", "[api/dtos]") {

    using splitio::components::models::Partition;
    using splitio::foundation::serialization::json::Serializer;
    using PartitionMapper = splitio::components::api::dtos::PartitionMapper<
        Serializer, 
        splitio::foundation::serialization::policies::Value>;

    auto parsed{Serializer::deserialize<PartitionMapper>(R"({"treatment": "on", "size": 50})")};
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result().treatment() == "on");
    REQUIRE(parsed.result().size() == 50);

    parsed = Serializer::deserialize<PartitionMapper>(R"({"treatent": "on", "size": 50})");
    REQUIRE(!parsed.has_result());
    REQUIRE(parsed.error() == Serializer::Error::DeserializationError);

    parsed = Serializer::deserialize<PartitionMapper>(R"({"treatment": null, "size": 50})");
    REQUIRE(!parsed.has_result());
    REQUIRE(parsed.error() == Serializer::Error::DeserializationError);

    parsed = Serializer::deserialize<PartitionMapper>(R"({})");
    REQUIRE(!parsed.has_result());
    REQUIRE(parsed.error() == Serializer::Error::DeserializationError);
 
    parsed = Serializer::deserialize<PartitionMapper>(R"({"treatment": 25, "size": 50})");
    REQUIRE(!parsed.has_result());
    REQUIRE(parsed.error() == Serializer::Error::DeserializationError);
 
    parsed = Serializer::deserialize<PartitionMapper>(R"({"treatment": "on", "size": null})");
    REQUIRE(!parsed.has_result());
    REQUIRE(parsed.error() == Serializer::Error::DeserializationError);
 
    parsed = Serializer::deserialize<PartitionMapper>(R"({"treatment": null, "sizes": 500})");
    REQUIRE(!parsed.has_result());
    REQUIRE(parsed.error() == Serializer::Error::DeserializationError);
 
    parsed = Serializer::deserialize<PartitionMapper>(R"({"treatment": null, "size": "lala"})");
    REQUIRE(!parsed.has_result());
    REQUIRE(parsed.error() == Serializer::Error::DeserializationError);
 
    parsed = Serializer::deserialize<PartitionMapper>(R"({"treatment": null, "size": true})");
    REQUIRE(!parsed.has_result());
    REQUIRE(parsed.error() == Serializer::Error::DeserializationError);
}



TEST_CASE("all_keys deserialization", "[api/dtos]") {

    using splitio::components::models::Matcher;
    using splitio::components::models::AllKeysMatcher;
    using splitio::foundation::serialization::json::Serializer;
    using MatcherMapper = splitio::components::api::dtos::MatcherMapper<
        Serializer, 
        splitio::foundation::serialization::policies::PolimorphicUniquePointer>;


    auto parsed{Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "ALL_KEYS",
        "negate": false,
        "keySelector": {"attribute": "some"}
    })")};
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(parsed.result()->type() == Matcher::Type::AllKeys);
    REQUIRE(!parsed.result()->negate());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "ALL_KEYS",
        "negate": false,
        "keySelector": {}
    })");
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute().empty());
    REQUIRE(parsed.result()->type() == Matcher::Type::AllKeys);
    REQUIRE(!parsed.result()->negate());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "ALL_KEYS",
        "negate": false
    })");
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute().empty());
    REQUIRE(parsed.result()->type() == Matcher::Type::AllKeys);
    REQUIRE(!parsed.result()->negate());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "ALL_KEYS",
        "negate": true
    })");
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute().empty());
    REQUIRE(parsed.result()->type() == Matcher::Type::AllKeys);
    REQUIRE(parsed.result()->negate());
}

TEST_CASE("in_segment deserialization", "[api/dtos]") {

    using splitio::components::models::Matcher;
    using splitio::components::models::InSegmentMatcher;
    using splitio::foundation::serialization::json::Serializer;
    using MatcherMapper = splitio::components::api::dtos::MatcherMapper<
        Serializer, 
        splitio::foundation::serialization::policies::PolimorphicUniquePointer>;

    auto parsed{Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "IN_SEGMENT",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "userDefinedSegmentMatcherData": {"segmentName": "someSegment"}
    })")};
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::InSegment);
    const auto* as_segment_matcher{static_cast<InSegmentMatcher*>(parsed.result().get())};
    REQUIRE(as_segment_matcher != nullptr);
    REQUIRE(as_segment_matcher->segment_name() == "someSegment");

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "IN_SEGMENT",
        "negate": false,
        "keySelector": {"attribute": "some"},
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "IN_SEGMENT",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "userDefinedSegmentMatcherData": {}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "IN_SEGMENT",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "userDefinedSegmentMatcherData": {"segmentName": ""}
    })");
    REQUIRE(!parsed.has_result());
}

TEST_CASE("whitelist deserialization", "[api/dtos]") {

    using splitio::components::models::Matcher;
    using splitio::components::models::WhitelistMatcher;
    using splitio::foundation::serialization::json::Serializer;
    using MatcherMapper = splitio::components::api::dtos::MatcherMapper<
        Serializer, 
        splitio::foundation::serialization::policies::PolimorphicUniquePointer>;

    auto parsed{Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "WHITELIST",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "whitelistMatcherData": {"whitelist": ["key1", "key2", "key3"]}
    })")};
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::Whitelist);
    const auto* as_segment_matcher{static_cast<WhitelistMatcher*>(parsed.result().get())};
    REQUIRE(as_segment_matcher != nullptr);
    REQUIRE(as_segment_matcher->whitelist() == std::set<std::string>{"key1", "key2", "key3"});

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "WHITELIST",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "whitelistMatcherData": {"whitelist": ["key1"]}
    })");
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::Whitelist);
    as_segment_matcher = static_cast<WhitelistMatcher*>(parsed.result().get());
    REQUIRE(as_segment_matcher != nullptr);
    REQUIRE(as_segment_matcher->whitelist() == std::set<std::string>{"key1"});

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "WHITELIST",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "whitelistMatcherData": {"whitelist": []}
    })");
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::Whitelist);
    as_segment_matcher = static_cast<WhitelistMatcher*>(parsed.result().get());
    REQUIRE(as_segment_matcher != nullptr);
    REQUIRE(as_segment_matcher->whitelist().empty());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "WHITELIST",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "whitelistMatcherData": {}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "WHITELIST",
        "negate": false,
        "keySelector": {"attribute": "some"},
    })");
    REQUIRE(!parsed.has_result());
}

TEST_CASE("unary-numeric deserialization", "[api/dtos]") {

    using splitio::components::models::Matcher;
    using splitio::components::models::NumericDataType;
    using splitio::components::models::EqualToMatcher;
    using splitio::components::models::GreaterThanOrEqualToMatcher;
    using splitio::components::models::LessThanOrEqualToMatcher;
    using splitio::foundation::serialization::json::Serializer;
    using MatcherMapper = splitio::components::api::dtos::MatcherMapper<
        Serializer, 
        splitio::foundation::serialization::policies::PolimorphicUniquePointer>;

    auto parsed{Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "EQUAL_TO",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {"dataType": "NUMBER", "value": 1}
    })")};
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::EqualTo);
    const auto* as_equalto_matcher{static_cast<EqualToMatcher*>(parsed.result().get())};
    REQUIRE(as_equalto_matcher != nullptr);
    REQUIRE(as_equalto_matcher->data_type() == NumericDataType::Number);
    REQUIRE(as_equalto_matcher->value() == 1);

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "EQUAL_TO",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {"dataType": "DATETIME", "value": 2}
    })");
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::EqualTo);
    as_equalto_matcher = static_cast<EqualToMatcher*>(parsed.result().get());
    REQUIRE(as_equalto_matcher != nullptr);
    REQUIRE(as_equalto_matcher->data_type() == NumericDataType::Datetime);
    REQUIRE(as_equalto_matcher->value() == 2);

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "EQUAL_TO",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {"dataType": "SOMETHINGELSE", "value": 2}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "EQUAL_TO",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {"value": 2}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "EQUAL_TO",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {"dataType": "NUMBER"}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "EQUAL_TO",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "GREATER_THAN_OR_EQUAL_TO",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {"dataType": "NUMBER", "value": 3}
    })");
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::GreaterThanOrEqualTo);
    const auto* as_greater_than_matcher{static_cast<GreaterThanOrEqualToMatcher*>(parsed.result().get())};
    REQUIRE(as_greater_than_matcher != nullptr);
    REQUIRE(as_greater_than_matcher->data_type() == NumericDataType::Number);
    REQUIRE(as_greater_than_matcher->value() == 3);

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "GREATER_THAN_OR_EQUAL_TO",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {"dataType": "DATETIME", "value": 4}
    })");
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::GreaterThanOrEqualTo);
    as_greater_than_matcher = static_cast<GreaterThanOrEqualToMatcher*>(parsed.result().get());
    REQUIRE(as_greater_than_matcher!= nullptr);
    REQUIRE(as_greater_than_matcher->data_type() == NumericDataType::Datetime);
    REQUIRE(as_greater_than_matcher->value() == 4);

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "GREATER_THAN_OR_EQUAL_TO",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {"dataType": "SOMETHINGELSE", "value": 2}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "GREATER_THAN_OR_EQUAL_TO",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {"value": 2}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "GREATER_THAN_OR_EQUAL_TO",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {"dataType": "NUMBER"}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "GREATER_THAN_OR_EQUAL_TO",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {}
    })");
    REQUIRE(!parsed.has_result());


    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "LESS_THAN_OR_EQUAL_TO",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {"dataType": "NUMBER", "value": 5}
    })");
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::LessThanOrEqualTo);
    const auto* as_less_than_matcher{static_cast<LessThanOrEqualToMatcher*>(parsed.result().get())};
    REQUIRE(as_less_than_matcher!= nullptr);
    REQUIRE(as_less_than_matcher->data_type() == NumericDataType::Number);
    REQUIRE(as_less_than_matcher->value() == 5);

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "LESS_THAN_OR_EQUAL_TO",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {"dataType": "DATETIME", "value": 6}
    })");
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::LessThanOrEqualTo);
    as_less_than_matcher = static_cast<LessThanOrEqualToMatcher*>(parsed.result().get());
    REQUIRE(as_less_than_matcher!= nullptr);
    REQUIRE(as_less_than_matcher->data_type() == NumericDataType::Datetime);
    REQUIRE(as_less_than_matcher->value() == 6);

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "LESS_THAN_OR_EQUAL_TO",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {"dataType": "SOMETHINGELSE", "value": 2}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "LESS_THAN_OR_EQUAL_TO",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {"value": 2}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "LESS_THAN_OR_EQUAL_TO",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {"dataType": "NUMBER"}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "LESS_THAN_OR_EQUAL_TO",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {}
    })");
    REQUIRE(!parsed.has_result());
}

TEST_CASE("between deserialization", "[api/dtos]") {

    using splitio::components::models::Matcher;
    using splitio::components::models::NumericDataType;
    using splitio::components::models::BetweenMatcher;
    using splitio::foundation::serialization::json::Serializer;
    using MatcherMapper = splitio::components::api::dtos::MatcherMapper<
        Serializer, 
        splitio::foundation::serialization::policies::PolimorphicUniquePointer>;

    auto parsed{Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "BETWEEN",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "betweenMatcherData": {"dataType": "NUMBER", "start": 1, "end": 2}
    })")};
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::Between);
    const auto* as_between_matcher{static_cast<BetweenMatcher*>(parsed.result().get())};
    REQUIRE(as_between_matcher != nullptr);
    REQUIRE(as_between_matcher->data_type() == NumericDataType::Number);
    REQUIRE(as_between_matcher->start() == 1);
    REQUIRE(as_between_matcher->end() == 2);

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "BETWEEN",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "betweenMatcherData": {"dataType": "DATETIME", "start": 3, "end": 4}
    })");
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::Between);
    as_between_matcher = static_cast<BetweenMatcher*>(parsed.result().get());
    REQUIRE(as_between_matcher != nullptr);
    REQUIRE(as_between_matcher->data_type() == NumericDataType::Datetime);
    REQUIRE(as_between_matcher->start() == 3);
    REQUIRE(as_between_matcher->end() == 4);

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "BETWEEN",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {"dataType": "SOMETHINGELSE", "value": 2}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "BETWEEN",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {"value": 2}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "BETWEEN",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {"dataType": "NUMBER"}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "BETWEEN",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {"dataType": "NUMBER", "start": 1}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "BETWEEN",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {"dataType": "NUMBER", "end": 3}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "BETWEEN",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "unaryNumericMatcherData": {}
    })");
    REQUIRE(!parsed.has_result());
}

TEST_CASE("set/string deserialization", "[api/dtos]") {

    using splitio::components::models::Matcher;
    using splitio::components::models::EqualToSetMatcher;
    using splitio::components::models::PartOfSetMatcher;
    using splitio::components::models::ContainsAllOfSetMatcher;
    using splitio::components::models::ContainsAnyOfSetMatcher;
    using splitio::components::models::StartsWithMatcher;
    using splitio::components::models::EndsWithMatcher;
    using splitio::components::models::ContainsStringMatcher;

    using splitio::foundation::serialization::json::Serializer;
    using MatcherMapper = splitio::components::api::dtos::MatcherMapper<
        Serializer, 
        splitio::foundation::serialization::policies::PolimorphicUniquePointer>;

    auto parsed{Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "EQUAL_TO_SET",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "whitelistMatcherData": {"whitelist": ["key1", "key2", "key3"]}
    })")};
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::EqualToSet);
    const auto* as_eq_set_matcher{static_cast<EqualToSetMatcher*>(parsed.result().get())};
    REQUIRE(as_eq_set_matcher != nullptr);
    REQUIRE(as_eq_set_matcher->set() == std::set<std::string>{"key1", "key2", "key3"});

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "PART_OF_SET",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "whitelistMatcherData": {"whitelist": ["key1", "key2", "key3"]}
    })");
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::PartOfSet);
    const auto* as_part_of_set_matcher{static_cast<PartOfSetMatcher*>(parsed.result().get())};
    REQUIRE(as_part_of_set_matcher != nullptr);
    REQUIRE(as_part_of_set_matcher->set() == std::set<std::string>{"key1", "key2", "key3"});

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "CONTAINS_ANY_OF_SET",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "whitelistMatcherData": {"whitelist": ["key1", "key2", "key3"]}
    })");
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::ContainsAnyOfSet);
    const auto* as_contains_any_of_set{static_cast<ContainsAnyOfSetMatcher*>(parsed.result().get())};
    REQUIRE(as_contains_any_of_set != nullptr);
    REQUIRE(as_contains_any_of_set->set() == std::set<std::string>{"key1", "key2", "key3"});

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "CONTAINS_ALL_OF_SET",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "whitelistMatcherData": {"whitelist": ["key1", "key2", "key3"]}
    })");
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::ContainsAllOfSet);
    const auto* as_contains_all_of_set{static_cast<ContainsAllOfSetMatcher*>(parsed.result().get())};
    REQUIRE(as_contains_all_of_set!= nullptr);
    REQUIRE(as_contains_all_of_set->set() == std::set<std::string>{"key1", "key2", "key3"});

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "STARTS_WITH",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "whitelistMatcherData": {"whitelist": ["key1", "key2", "key3"]}
    })");
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::StartsWith);
    const auto* as_starts_with{static_cast<StartsWithMatcher*>(parsed.result().get())};
    REQUIRE(as_starts_with != nullptr);
    REQUIRE(as_starts_with->whitelist() == std::set<std::string>{"key1", "key2", "key3"});

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "ENDS_WITH",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "whitelistMatcherData": {"whitelist": ["key1", "key2", "key3"]}
    })");
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::EndsWith);
    const auto* as_ends_with{static_cast<EndsWithMatcher*>(parsed.result().get())};
    REQUIRE(as_ends_with != nullptr);
    REQUIRE(as_ends_with->whitelist() == std::set<std::string>{"key1", "key2", "key3"});

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "CONTAINS_STRING",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "whitelistMatcherData": {"whitelist": ["key1", "key2", "key3"]}
    })");
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::ContainsString);
    const auto* as_contains_string{static_cast<ContainsStringMatcher*>(parsed.result().get())};
    REQUIRE(as_contains_string != nullptr);
    REQUIRE(as_contains_string->whitelist() == std::set<std::string>{"key1", "key2", "key3"});

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "CONTAINS_ALL_OF_SET",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "whitelistMatcherData": {"whitelist": [1]}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "CONTAINS_ALL_OF_SET",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "whitelistMatcherData": {"whitelist": [}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "CONTAINS_ALL_OF_SET",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "whitelistMatcherData": {}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "CONTAINS_ALL_OF_SET",
        "negate": false,
        "keySelector": {"attribute": "some"},
    })");
    REQUIRE(!parsed.has_result());
}

TEST_CASE("dependency deserialization", "[api/dtos]") {

    using splitio::components::models::Matcher;
    using splitio::components::models::DependencyMatcher;
    using splitio::foundation::serialization::json::Serializer;
    using MatcherMapper = splitio::components::api::dtos::MatcherMapper<
        Serializer, 
        splitio::foundation::serialization::policies::PolimorphicUniquePointer>;

    auto parsed{Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "IN_SPLIT_TREATMENT",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "dependencyMatcherData": {"split": "some_split", "treatment": "on"}
    })")};
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::InSplitTreatment);
    const auto* as_dependency_matcher{static_cast<DependencyMatcher*>(parsed.result().get())};
    REQUIRE(as_dependency_matcher != nullptr);
    REQUIRE(as_dependency_matcher->split() == "some_split");
    REQUIRE(as_dependency_matcher->treatment() == "on");

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "IN_SPLIT_TREATMENT",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "dependencyMatcherData": {}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "IN_SPLIT_TREATMENT",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "dependencyMatcherData": {"split": "some_split"}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "IN_SPLIT_TREATMENT",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "dependencyMatcherData": {"treatment": "on"}
    })");
    REQUIRE(!parsed.has_result());

}

TEST_CASE("boolean deserialization", "[api/dtos]") {

    using splitio::components::models::Matcher;
    using splitio::components::models::BooleanMatcher;
    using splitio::foundation::serialization::json::Serializer;
    using MatcherMapper = splitio::components::api::dtos::MatcherMapper<
        Serializer, 
        splitio::foundation::serialization::policies::PolimorphicUniquePointer>;

    auto parsed{Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "EQUAL_TO_BOOLEAN",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "booleanMatcherData": true
    })")};
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::EqualToBoolean);
    const auto* as_boolean_matcher{static_cast<BooleanMatcher*>(parsed.result().get())};
    REQUIRE(as_boolean_matcher != nullptr);
    REQUIRE(as_boolean_matcher->value());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "IN_SPLIT_TREATMENT",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "booleanMatcherData": {}
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "IN_SPLIT_TREATMENT",
        "negate": false,
        "keySelector": {"attribute": "some"},
    })");
    REQUIRE(!parsed.has_result());
}

TEST_CASE("regex deserialization", "[api/dtos]") {

    using splitio::components::models::Matcher;
    using splitio::components::models::RegexMatcher;
    using splitio::foundation::serialization::json::Serializer;
    using MatcherMapper = splitio::components::api::dtos::MatcherMapper<
        Serializer, 
        splitio::foundation::serialization::policies::PolimorphicUniquePointer>;

    auto parsed{Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "MATCHES_STRING",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "stringMatcherData": "^[a-z]ABC123$"
    })")};
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result()->attribute() == "some");
    REQUIRE(!parsed.result()->negate());
    REQUIRE(parsed.result()->type() == Matcher::Type::MatchesString);
    const auto* as_regex_matcher{static_cast<RegexMatcher*>(parsed.result().get())};
    REQUIRE(as_regex_matcher != nullptr);

    // Because std::regex objects have no equality operator (and bit-by-bit comparison won't work
    // since they store data in heap) we run some quick tests against the parsed regex and an identical one,
    // and check that they yield the same result.
    std::regex expected{"^[a-z]ABC123$"};
    const auto& actual{as_regex_matcher->regex()};
    for (const auto& test : std::vector<std::string>{"aABC123", "bABC123", "zABC123", "XABC123", "X"}) {
        REQUIRE(std::regex_match(test, expected) == std::regex_match(test, actual));
    }

    parsed = Serializer::deserialize<MatcherMapper>(R"({
        "matcherType": "MATCHES_STRING",
        "negate": false,
        "keySelector": {"attribute": "some"},
        "stringMatcherData": {}
    })");
    REQUIRE(!parsed.has_result());
}

TEST_CASE("condition deserialization", "[api/dtos]")
{
    using splitio::components::models::Matcher;
    using splitio::components::models::Condition;
    using splitio::foundation::serialization::json::Serializer;
    using ConditionMapper = splitio::components::api::dtos::ConditionMapper<
        Serializer, 
        splitio::foundation::serialization::policies::Value>;

    auto parsed{Serializer::deserialize<ConditionMapper>(R"({
        "partitions": [
            {"treatment": "on", "size": 50},
            {"treatment": "off", "size": 50}
        ],
        "conditionType": "WHITELIST",
        "label": "some_label",
        "matcherGroup": {
            "matchers": [
                {
                    "matcherType": "ALL_KEYS",
                    "negate": false
                }
            ],
            "combiner": "AND"
        }
    })")};
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result().combiner() == Condition::Combiner::And);
    REQUIRE(parsed.result().label() == "some_label");
    REQUIRE(parsed.result().type() == Condition::Type::Whitelist);
    REQUIRE(parsed.result().partitions().size() == 2);
    REQUIRE(parsed.result().partitions()[0].treatment() == "on");
    REQUIRE(parsed.result().partitions()[0].size() == 50);
    REQUIRE(parsed.result().partitions()[1].treatment() == "off");
    REQUIRE(parsed.result().partitions()[1].size() == 50);
    REQUIRE(parsed.result().matchers().size() == 1);
    REQUIRE(parsed.result().matchers()[0]->attribute().empty());
    REQUIRE(!parsed.result().matchers()[0]->negate());
    REQUIRE(parsed.result().matchers()[0]->type() == Matcher::Type::AllKeys);

    parsed = Serializer::deserialize<ConditionMapper>(R"({
        "partitions": [
            {"treatment": "A", "size": 10},
            {"treatment": "B", "size": 90}
        ],
        "conditionType": "ROLLOUT",
        "label": "some_label",
        "matcherGroup": {
            "matchers": [
                {
                    "matcherType": "EQUAL_TO_BOOLEAN",
                    "booleanMatcherData": true,
                    "negate": true
                }
            ],
            "combiner": "AND"
        }
    })");
    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result().combiner() == Condition::Combiner::And);
    REQUIRE(parsed.result().label() == "some_label");
    REQUIRE(parsed.result().type() == Condition::Type::Rollout);
    REQUIRE(parsed.result().partitions().size() == 2);
    REQUIRE(parsed.result().partitions()[0].treatment() == "A");
    REQUIRE(parsed.result().partitions()[0].size() == 10);
    REQUIRE(parsed.result().partitions()[1].treatment() == "B");
    REQUIRE(parsed.result().partitions()[1].size() == 90);
    REQUIRE(parsed.result().matchers().size() == 1);
    REQUIRE(parsed.result().matchers()[0]->attribute().empty());
    REQUIRE(parsed.result().matchers()[0]->negate());
    REQUIRE(parsed.result().matchers()[0]->type() == Matcher::Type::EqualToBoolean);

    parsed = Serializer::deserialize<ConditionMapper>(R"({
        "conditionType": "ROLLOUT",
        "label": "some_label",
        "matcherGroup": {
            "matchers": [
                {
                    "matcherType": "EQUAL_TO_BOOLEAN",
                    "booleanMatcherData": true,
                    "negate": true
                }
            ],
            "combiner": "AND"
        }
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<ConditionMapper>(R"({
        "partitions": [
            {"treatment": "A", "size": 10},
            {"treatment": "B", "size": 90}
        ],
        "label": "some_label",
        "matcherGroup": {
            "matchers": [
                {
                    "matcherType": "EQUAL_TO_BOOLEAN",
                    "booleanMatcherData": true,
                    "negate": true
                }
            ],
            "combiner": "AND"
        }
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<ConditionMapper>(R"({
        "partitions": [
            {"treatment": "A", "size": 10},
            {"treatment": "B", "size": 90}
        ],
        "conditionType": "ROLLOUT",
        "matcherGroup": {
            "matchers": [
                {
                    "matcherType": "EQUAL_TO_BOOLEAN",
                    "booleanMatcherData": true,
                    "negate": true
                }
            ],
            "combiner": "AND"
        }
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<ConditionMapper>(R"({
        "partitions": [
            {"treatment": "A", "size": 10},
            {"treatment": "B", "size": 90}
        ],
        "conditionType": "ROLLOUT",
        "label": "some_label",
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<ConditionMapper>(R"({
        "partitions": [
            {"treatment": "A", "size": 10},
            {"treatment": "B", "size": 90}
        ],
        "conditionType": "ROLLOUT",
        "label": "some_label",
        "matcherGroup": {
            "matchers": [
                {
                    "booleanMatcherData": true,
                    "negate": true
                }
            ],
            "combiner": "AND"
        }
    })");
    REQUIRE(!parsed.has_result());

    parsed = Serializer::deserialize<ConditionMapper>(R"({
        "partitions": [
            {"treatment": "A", "size": 10},
            {"treatment": "B", "size": 90}
        ],
        "conditionType": "ROLLOUT",
        "label": "some_label",
        "matcherGroup": {
            "matchers": [
                {
                    "matcherType": "EQUAL_TO_BOOLEAN",
                    "booleanMatcherData": true,
                    "negate": true
                }
            ],
        }
    })");
    REQUIRE(!parsed.has_result());
}

TEST_CASE("split deserialization", "[api/dtos]")
{
    using splitio::components::models::Split;
    using splitio::components::models::Condition;
    using splitio::components::models::Matcher;
    using splitio::foundation::serialization::json::Serializer;
    using SplitMapper = splitio::components::api::dtos::SplitMapper<
        Serializer, 
        splitio::foundation::serialization::policies::Value>;

    auto parsed{Serializer::deserialize<SplitMapper>(R"({
        "changeNumber": 123,
        "trafficTypeName": "user",
        "name": "some_name",
        "trafficAllocation": 100,
        "trafficAllocationSeed": 123456,
        "seed": 321654,
        "status": "ACTIVE",
        "killed": false,
        "defaultTreatment": "off",
        "algo": 2,
        "conditions": [
            {
                "partitions": [
                    {"treatment": "on", "size": 50},
                    {"treatment": "off", "size": 50}
                ],
                "conditionType": "WHITELIST",
                "label": "some_label",
                "matcherGroup": {
                    "matchers": [
                        {
                            "matcherType": "WHITELIST",
                            "whitelistMatcherData": {
                                "whitelist": ["k1", "k2", "k3"]
                            },
                            "negate": false
                        }
                    ],
                    "combiner": "AND"
                }
            },
            {
                "partitions": [
                    {"treatment": "on", "size": 25},
                    {"treatment": "off", "size": 75}
                ],
                "conditionType": "WHITELIST",
                "label": "some_other_label",
                "matcherGroup": {
                    "matchers": [
                        {
                            "matcherType": "ALL_KEYS",
                            "negate": false
                        }
                    ],
                    "combiner": "AND"
                }
            }
        ],
        "configurations": {
            "on": "{\"color\": \"blue\", \"size\": 13}"
        }
    })")};
    REQUIRE(parsed.has_result());
    const auto& res{parsed.result()};
    REQUIRE(res.change_number() == 123);
    REQUIRE(res.traffic_type() == "user");
    REQUIRE(res.name() == "some_name");
    REQUIRE(res.traffic_allocation() == 100);
    REQUIRE(res.traffic_allocation_seed() == 123456);
    REQUIRE(res.seed() == 321654);
    REQUIRE(!res.killed());
    REQUIRE(res.default_treatment() == "off");
    REQUIRE(res.algo() == Split::BucketingAlgorithm::Murmur);
    REQUIRE(res.conditions().size() == 2);
    REQUIRE(res.configs().size() == 1);
    auto on_cfg{res.configs().find("on")};
    REQUIRE(on_cfg != res.configs().end());
    REQUIRE(on_cfg->second == R"({"color": "blue", "size": 13})");

    const auto& c1{res.conditions()[0]};
    REQUIRE(c1.combiner() == Condition::Combiner::And);
    REQUIRE(c1.label() == "some_label");
    REQUIRE(c1.partitions().size() == 2);
    REQUIRE(c1.partitions()[0].treatment() == "on");
    REQUIRE(c1.partitions()[0].size() == 50);
    REQUIRE(c1.partitions()[1].treatment() == "off");
    REQUIRE(c1.partitions()[1].size() == 50);
    REQUIRE(c1.type() == Condition::Type::Whitelist);
    REQUIRE(c1.matchers().size() == 1);
    const auto* as_whitelist{static_cast<splitio::components::models::WhitelistMatcher*>(c1.matchers()[0].get())};
    REQUIRE(as_whitelist->attribute().empty());
    REQUIRE(!as_whitelist->negate());
    REQUIRE(as_whitelist->type() == Matcher::Type::Whitelist);
    REQUIRE(as_whitelist->whitelist() == std::set<std::string>{"k1", "k2", "k3"});

    const auto& c2{res.conditions()[1]};
    REQUIRE(c2.combiner() == Condition::Combiner::And);
    REQUIRE(c2.label() == "some_other_label");
    REQUIRE(c2.partitions().size() == 2);
    REQUIRE(c2.partitions()[0].treatment() == "on");
    REQUIRE(c2.partitions()[0].size() == 25);
    REQUIRE(c2.partitions()[1].treatment() == "off");
    REQUIRE(c2.partitions()[1].size() == 75);
    REQUIRE(c2.type() == Condition::Type::Whitelist);
    REQUIRE(c2.matchers().size() == 1);
    const auto* as_all_keys{static_cast<splitio::components::models::AllKeysMatcher*>(c2.matchers()[0].get())};
    REQUIRE(as_all_keys->attribute().empty());
    REQUIRE(!as_all_keys->negate());
    REQUIRE(as_all_keys->type() == Matcher::Type::AllKeys);
}

TEST_CASE("split changes deserialization", "[api/dtos]")
{
    using splitio::foundation::serialization::json::Serializer;

    using SplitChangesMapper = splitio::components::api::dtos::SplitChangesMapper<
        Serializer,
        splitio::foundation::serialization::policies::Value>;

    auto parsed{Serializer::deserialize<SplitChangesMapper>(R"({
        "splits": [{
            "changeNumber": 123,
            "trafficTypeName": "user",
            "name": "some_name",
            "trafficAllocation": 100,
            "trafficAllocationSeed": 123456,
            "seed": 321654,
            "status": "ACTIVE",
            "killed": false,
            "defaultTreatment": "off",
            "algo": 2,
            "conditions": [
                {
                    "partitions": [{"treatment": "on", "size": 50}, {"treatment": "off", "size": 50}],
                    "conditionType": "WHITELIST",
                    "label": "some_label",
                    "matcherGroup": {
                        "matchers": [{ "matcherType": "ALL_KEYS", "negate": false } ],
                        "combiner": "AND"
                    }
                }
            ]
        }],
        "since": -1,
        "till": 123
    })")};

    REQUIRE(parsed.has_result());
    REQUIRE(parsed.result().splits().size() == 1);
    REQUIRE(parsed.result().since() == -1);
    REQUIRE(parsed.result().till() == 123);

}
