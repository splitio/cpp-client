#include <catch2/catch.hpp>

#include <splitio/foundation/coreutil/expected.hpp>

#include <string>
#include <vector>
#include <cstdint>
#include <cstring>

using splitio::foundation::coreutil::Expected;
using splitio::foundation::coreutil::Unexpected;

TEST_CASE("Expected::Basic usage", "[Expected]") {
    using ExpSI = Expected<std::string, int>;
    using UnexI = Unexpected<int>;
    ExpSI success{"success"};
    REQUIRE(success.has_result());
    REQUIRE(success.result() == "success");

    ExpSI failure{UnexI{32}};
    REQUIRE(!failure.has_result());
    REQUIRE(failure.error() == 32);
}
