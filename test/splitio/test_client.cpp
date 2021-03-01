#include "splitio/attributes.hpp"
#include "splitio/client.hpp"

#include "catch2/catch.hpp"

TEST_CASE("factory/client/manager basic tests", "[factory]")
{
    auto factory = splitio::Factory::create("some apikey", nullptr);
    REQUIRE(factory.client().get_treatment("key", "feature") == "control");
    REQUIRE(factory.client().get_treatment("key", "feature", splitio::Attributes{{"some", "attr"}}) == "control");
    REQUIRE(factory.client().get_treatment_with_config("key", "feature") == splitio::TreatmentWithConfig{"control", ""});
    REQUIRE(factory.client().get_treatment_with_config("key", "feature", splitio::Attributes{{"some", "attr"}}) == splitio::TreatmentWithConfig{"control", ""});
    REQUIRE_FALSE(factory.client().track("someKey", "someTrafficType", "someEventType"));
    REQUIRE_FALSE(factory.client().track("someKey", "someTrafficType", "someEventType", 0.25));
    REQUIRE_FALSE(factory.manager().split("someSplit").ok());
    REQUIRE_FALSE(factory.manager().splits().ok());
    REQUIRE_FALSE(factory.manager().split_names().ok());
}
