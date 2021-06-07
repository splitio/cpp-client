#include <catch2/catch.hpp>

#include <splitio/foundation/coreutil/anyit.hpp>

using splitio::foundation::coreutil::AnyForwardIterator;

// containers
#include <vector>
#include <list>

TEST_CASE("basic inc-/decrement", "[basic]")
{

    std::vector<int> vc = { 5,10,20 };
    std::list<int> vl = { 6, 11, 21, 33 };

    SECTION("normal increment")
    {
        AnyForwardIterator<int> it(vc.begin());
        auto itc = vc.begin();
        for (;it != vc.end(); ++it, ++itc)
            REQUIRE(*it == *itc);
    }
    SECTION("increment with conatiner switch")
    {
        AnyForwardIterator<int> it(vc.begin());
        auto itc = vc.begin();
        for (; it != vc.end(); ++it, ++itc)
            REQUIRE(*it == *itc);
        it = vl.begin();
        auto itl = vl.begin();
        for (; it != vl.end(); ++it, ++itl)
            REQUIRE(*it == *itl);
    }
    
    SECTION("assign from any_vector")
    {
        AnyForwardIterator<int> it_src(vc.begin());
        AnyForwardIterator<int> it(it_src);
        REQUIRE(it_src == it);
        REQUIRE(*it_src == *it);
        it_src = it;
        REQUIRE(it_src == it);
        REQUIRE(*it_src == *it);
    }

    SECTION("compare with non-any")
    {
        AnyForwardIterator<int> it_src(vc.begin());
        REQUIRE(it_src == vc.begin());
        REQUIRE(it_src != vc.end());
    }

    SECTION("l-value construct")
    {
        AnyForwardIterator<int> it(AnyForwardIterator<int>(vc.begin()));
        REQUIRE(it == vc.begin());
        it = AnyForwardIterator<int>(vc.end());
        REQUIRE(it == vc.end());
    }

    SECTION("small iterator")
    {
        AnyForwardIterator<int> it(vc.begin());
        int* itc = vc.data();
        for (size_t idx = 0; idx < vc.size(); ++it, ++itc, ++idx)
            REQUIRE(*it == *itc);
    }
}
