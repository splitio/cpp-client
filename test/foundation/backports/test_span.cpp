#include <catch2/catch.hpp>
#include <splitio/foundation/backports/span.hpp>

#include <deque>

using splitio::foundation::backports::span;

TEST_CASE("default construction", "[constructors]")
{
    static_assert(std::is_nothrow_default_constructible<span<int>>::value, "");
    constexpr span<int> S{};
    static_assert(S.size() == 0, ""); // NOLINT(readability-container-size-empty)
    static_assert(S.data() == nullptr, "");
    REQUIRE(S.begin() == S.end());
}

TEST_CASE("(pointer, length) construction", "[constructors]")
{
    static_assert(std::is_constructible<span<int>, int*, int>::value, "");
    static_assert(std::is_constructible<span<const int>, int*, int>::value, "");
    static_assert(std::is_constructible<span<const int>, const int*, int>::value, "");

    int arr[] = {1, 2, 3}; //NOLINT(modernize-avoid-c-arrays)
    span<int> s(arr, 3);

    REQUIRE(s.size() == 3);
    REQUIRE(s.data() == arr);
    REQUIRE(s.begin() == std::begin(arr));
    REQUIRE(s.end() == std::end(arr));
}

TEST_CASE("(pointer, pointer) construction", "[constructors]")
{
    static_assert(std::is_constructible<span<int>, int*, int*>::value, "");
    static_assert(!std::is_constructible<span<int>, float*, float*>::value, "");

    int arr[] = {1, 2, 3}; //NOLINT(modernize-avoid-c-arrays)
    span<int> s{arr, arr + 3};
    REQUIRE(s.size() == 3);
    REQUIRE(s.data() == arr);
    REQUIRE(s.begin() == std::begin(arr));
    REQUIRE(s.end() == std::end(arr));
}

TEST_CASE("C array construction", "[constructors]")
{
    using int_array_t = int[3]; //NOLINT(modernize-avoid-c-arrays)
    using float_array_t = float[3]; //NOLINT(modernize-avoid-c-arrays)

    static_assert(std::is_nothrow_constructible<span<int>, int_array_t&>::value, "");
    static_assert(!std::is_constructible<span<int>, int_array_t const&>::value, "");
    static_assert(!std::is_constructible<span<int>, float_array_t>::value, "");

    static_assert(std::is_nothrow_constructible<span<const int>, int_array_t&>::value, "");
    static_assert(std::is_nothrow_constructible<span<const int>, int_array_t const&>::value, "");
    static_assert(!std::is_constructible<span<const int>, float_array_t>::value, "");

    SECTION("non-const, dynamic size")
    {
        int arr[] = {1, 2, 3}; //NOLINT(modernize-avoid-c-arrays)
        span<int> s{arr};
        REQUIRE(s.size() == 3);
        REQUIRE(s.data() == arr);
        REQUIRE(s.begin() == std::begin(arr));
        REQUIRE(s.end() == std::end(arr));
    }

    SECTION("const, dynamic size")
    {
        int arr[] = {1, 2, 3}; //NOLINT(modernize-avoid-c-arrays)
        span<int const> s{arr};
        REQUIRE(s.size() == 3);
        REQUIRE(s.data() == arr);
        REQUIRE(s.begin() == std::begin(arr));
        REQUIRE(s.end() == std::end(arr));
    }
}

TEST_CASE("std::array construction", "[observers]")
{
    using int_array_t = std::array<int, 3>;
    using float_array_t = std::array<float, 3>;
    using zero_array_t = std::array<int, 0>;

    static_assert(std::is_nothrow_constructible<span<int>, int_array_t&>::value, "");
    static_assert(!std::is_constructible<span<int>, int_array_t const&>::value, "");
    static_assert(!std::is_constructible<span<int>, float_array_t>::value, "");

    static_assert(std::is_nothrow_constructible<span<const int>, int_array_t&>::value, "");
    static_assert(std::is_nothrow_constructible<span<const int>, int_array_t const&>::value, "");
    static_assert(!std::is_constructible<span<const int>, float_array_t const&>::value, "");
    static_assert(std::is_constructible<span<int>, zero_array_t&>::value, "");
    static_assert(!std::is_constructible<span<int>, const zero_array_t&>::value, "");
    static_assert(std::is_constructible<span<const int>, zero_array_t&>::value, "");
    static_assert(std::is_constructible<span<const int>, const zero_array_t&>::value, "");

    SECTION("non-const, dynamic size")
    {
        int_array_t arr = {1, 2, 3};
        span<int> s{arr};
        REQUIRE(s.size() == 3);
        REQUIRE(s.data() == arr.data());
        REQUIRE(s.begin() == arr.data());
        REQUIRE(s.end() == arr.data() + 3);
    }

    SECTION("const, dynamic size")
    {
        int_array_t arr = {1, 2, 3};
        span<int const> s{arr};
        REQUIRE(s.size() == 3);
        REQUIRE(s.data() == arr.data());
        REQUIRE(s.begin() == arr.data());
        REQUIRE(s.end() == arr.data() + 3);
    }
}

TEST_CASE("Construction from other containers", "[observers]")
{
    using vec_t = std::vector<int>;
    using deque_t = std::deque<int>;

    static_assert(std::is_constructible<span<int>, vec_t&>::value, "");
    static_assert(!std::is_constructible<span<int>, const vec_t&>::value, "");
    static_assert(!std::is_constructible<span<int>, const deque_t&>::value, "");

    static_assert(std::is_constructible<span<const int>, vec_t&>::value, "");
    static_assert(std::is_constructible<span<const int>, const vec_t&>::value, "");
    static_assert(!std::is_constructible<span<const int>, const deque_t&>::value, "");

    static_assert(!std::is_constructible<span<bool>, std::vector<bool>&>::value, "");
    static_assert(!std::is_constructible<span<const bool>, const std::vector<bool>&>::value, "");

    SECTION("non-const, dynamic size")
    {
        vec_t arr = {1, 2, 3};
        span<int> s{arr};
        REQUIRE(s.size() == 3);
        REQUIRE(s.data() == arr.data());
        REQUIRE(s.begin() == arr.data());
        REQUIRE(s.end() == arr.data() + 3);
    }

    SECTION("const, dynamic size")
    {
        vec_t arr = {1, 2, 3};
        span<int const> s{arr};
        REQUIRE(s.size() == 3);
        REQUIRE(s.data() == arr.data());
        REQUIRE(s.begin() == arr.data());
        REQUIRE(s.end() == arr.data() + 3);
    }
}

TEST_CASE("first, last, subspan", "[observers]")
{
    SECTION("first(n)")
    {
        int arr[] = {1, 2, 3, 4, 5}; //NOLINT(modernize-avoid-c-arrays)
        span<int> s{arr};
        auto f = s.first(3);

        static_assert(std::is_same<decltype(f), span<int>>::value, "");
        REQUIRE(f.size() == 3);
        REQUIRE(f.data() == arr);
        REQUIRE(f.begin() == arr);
        REQUIRE(f.end() == arr + 3);
    }

    SECTION("last(n)")
    {
        int arr[] = {1, 2, 3, 4, 5}; //NOLINT(modernize-avoid-c-arrays)
        span<int> s{arr};
        auto l = s.last(3);

        static_assert(std::is_same<decltype(l), span<int>>::value, "");
        REQUIRE(l.size() == 3);
        REQUIRE(l.data() == arr + 2);
        REQUIRE(l.begin() == arr + 2);
        REQUIRE(l.end() == std::end(arr));
    }

    SECTION("subspan(n)")
    {
        int arr[] = {1, 2, 3, 4, 5}; //NOLINT(modernize-avoid-c-arrays)
        span<int> s{arr};
        auto ss = s.subspan(1, 2);

        static_assert(std::is_same<decltype(ss), span<int>>::value, "");
        REQUIRE(ss.size() == 2);
        REQUIRE(ss.data() == arr + 1);
        REQUIRE(ss.begin() == arr + 1);
        REQUIRE(ss.end() == arr + 1 + 2);
    }
}

TEST_CASE("constexpr spans")
{
    // We already use this everywhere, but whatever
    constexpr span<int> Empty{};
    static_assert(Empty.size() == 0, ""); // NOLINT(readability-container-size-empty)
    static_assert(Empty.empty(), "");

    constexpr int Arr[] = {1, 2, 3}; // NOLINT(modernize-avoid-c-arrays)
    static_assert(span<const int>{Arr}.size() == 3, "");
    static_assert(!span<const int>{Arr}.empty(), "");
}

TEST_CASE("random access")
{
    constexpr int Arr[] = {1, 2, 3}; // NOLINT(modernize-avoid-c-arrays)
    span<const int> s{Arr};

    REQUIRE(s[0] == Arr[0]);
    REQUIRE(s[1] == Arr[1]);
    REQUIRE(s[2] == Arr[2]);
}

TEST_CASE("span iterator support")
{
    {
        std::vector<int> vec;
        span<int> s{vec};
        std::sort(s.begin(), s.end());
        REQUIRE(std::is_sorted(vec.cbegin(), vec.cend()));
    }

    {
        const std::vector<int> vec{1, 2, 3};
        span<const int> s{vec};
        REQUIRE(std::equal(s.rbegin(), s.rend(), vec.crbegin()));
    }
}
