#include <catch2/catch.hpp>

#include <splitio/foundation/coreutil/tsstack.hpp>

using splitio::foundation::coreutil::ThreadSafeStack;

TEST_CASE("ThreadSafeStack::Basic", "[ThreadSafeStack]") // NOLINT
{
    ThreadSafeStack<int> ints;
    REQUIRE(ints.empty());

    ints.push(1);
    REQUIRE(!ints.empty());
    REQUIRE(ints.size() == 1);
    REQUIRE(ints.top() == 1);

    ints.push(2);
    REQUIRE(ints.size() == 2);
    REQUIRE(ints.top() == 2);

    ints.push(3);
    REQUIRE(ints.size() == 3);
    REQUIRE(ints.top() == 3);
    
    for (auto x{3}; x > 0; --x) {
        auto res{ints.atomic_pop()};
        REQUIRE(res.has_result());
        REQUIRE(res.result() == x);
    }
}
