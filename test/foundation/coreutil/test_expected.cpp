#include <catch2/catch.hpp>

#include <splitio/foundation/coreutil/expected.hpp>

#include <string>
#include <vector>
#include <cstdint>
#include <cstring>

using splitio::foundation::coreutil::Expected;
using splitio::foundation::coreutil::if_all;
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

TEST_CASE("[Expected] - ResultType Copy Constructor")
{
    std::string original{"relatively long string to be stored in heap"};
    Expected<std::string, bool> from_copy{original};
    REQUIRE(from_copy.has_result());
    REQUIRE(from_copy.result() == original);
    REQUIRE(&from_copy.result()[0] != &original[0]); // different addresses, argument was copied, not moved.
}

TEST_CASE("[Expected] - Unexpected CR Constructor")
{
    std::string original{"relatively long string to be stored in heap"};
    Expected<bool, std::string> from_copy{Unexpected<std::string>{original}};
    REQUIRE(!from_copy.has_result());
    REQUIRE(from_copy.error() == original);
    REQUIRE(&from_copy.error()[0] != &original[0]); // different addresses, argument was copied, not moved.
}

TEST_CASE("[Expected] - Unexpected disambiguation")
{
    using E = Expected<int, int>;
    using U = Unexpected<int>;

    E ok{1};
    E wrong{U{1}};
    REQUIRE(ok.has_result());
    REQUIRE(ok.result() == 1);
    REQUIRE(!wrong.has_result());
    REQUIRE(wrong.error() == 1);
}

TEST_CASE("[Expected] - Unexpected RVR Constructor")
{
    std::string original{"relatively long string to be stored in heap"};
    const auto* original_address = &original[0];
    Expected<bool, std::string> from_move{Unexpected<std::string>{std::move(original)}};
    REQUIRE(!from_move.has_result());
    REQUIRE(from_move.error() == "relatively long string to be stored in heap");
    REQUIRE(&from_move.error()[0] == original_address); // same addresses, original object was moved from.
}

class ok_type //NOLINT
{
    public:
    ~ok_type() { ++counter_; }
    static int count() { return counter_; }
    private:
    static int counter_;
};

class error_type //NOLINT
{
    public:
    ~error_type() { ++counter_; }
    static int count() { return counter_; }
    private:
    static int counter_;
};

int ok_type::counter_ = 0;
int error_type::counter_ = 0;

TEST_CASE("[Expected] - Destructor")
{
    using E = Expected<ok_type, error_type>;
    using U = Unexpected<error_type>;

    // Only ok_type destructor gets called
    { auto ok{E{ok_type{}}}; REQUIRE(ok.has_result()); }
    REQUIRE(ok_type::count() == 2); // one for the local ok_type object passed to the constructor, another for the expected destructor
    REQUIRE(error_type::count() == 0); 

    // Only error_type destructor gets called
    { auto err{E{U{error_type{}}}}; REQUIRE(!err.has_result()); }
#ifndef _WIN32
    REQUIRE(error_type::count() == 3); // same as with ok_type + 1 for the temporary unexpected destructor
#else
    // TODO(mredolatti): Check why this happens
    REQUIRE(error_type::count() == 4); // same as with ok_type + 1 for the temporary unexpected destructor
#endif
    REQUIRE(ok_type::count() == 2);  // because of the previous destruction.
}

TEST_CASE("[Expected] - Copy constructor")
{
    using E = Expected<std::string, int>;
    using U = Unexpected<int>;

    E e1{"a long string to go in heap."};
    E e2{e1}; //NOLINT
    REQUIRE((e1.has_result() && e2.has_result()));
    REQUIRE(e1.result() == e2.result());

    E e3{U{5}};
    E e4{e3}; //NOLINT
    REQUIRE((!e3.has_result() && !e4.has_result()));
    REQUIRE(e3.error() == e4.error());
}

TEST_CASE("[Expected] - Move constructor")
{
    using E = Expected<std::string, std::vector<int>>;
    using U = Unexpected<std::vector<int>>;

    E e1{"a long string to go in heap."};
    REQUIRE(e1.has_result());
    const auto* original_address{&e1.result()[0]};

    E e2{std::move(e1)};
    REQUIRE(e2.has_result());
    REQUIRE(e2.result() == "a long string to go in heap.");
    REQUIRE(&e2.result()[0] == original_address);

    E e3{U{{1, 2, 3}}};
    REQUIRE(!e3.has_result());
    const auto* original_address2{&e3.error()[0]};

    E e4{std::move(e3)};
    REQUIRE(!e4.has_result());
    REQUIRE(e4.error() == std::vector<int>{1, 2, 3});
    REQUIRE(&e4.error()[0] == original_address2);
}

TEST_CASE("[Expected] - Copy assignment operator")
{
    using E = Expected<std::string, int>;
    using U = Unexpected<int>;

    E e1{"a long string to go in heap."};
    E e2{"nonimportant"};
    e2 = e1;
    REQUIRE((e1.has_result() && e2.has_result()));
    REQUIRE(e1.result() == e2.result());

    E e3{U{5}};
    E e4{U{8}};
    e4 = e3;
    REQUIRE((!e3.has_result() && !e4.has_result()));
    REQUIRE(e3.error() == e4.error());
}

TEST_CASE("[Expected] - Move assignment operator")
{
    using E = Expected<std::string, std::vector<int>>;
    using U = Unexpected<std::vector<int>>;

    E e1{"a long string to go in heap."};
    REQUIRE(e1.has_result());
    const auto* original_address{&e1.result()[0]};

    E e2{"nonimportant"};
    e2 = std::move(e1);
    REQUIRE(e2.has_result());
    REQUIRE(e2.result() == "a long string to go in heap.");
    REQUIRE(&e2.result()[0] == original_address);

    E e3{U{{1, 2, 3}}};
    REQUIRE(!e3.has_result());
    const auto* original_address2{&e3.error()[0]};

    E e4{U{{8}}};
    e4 = std::move(e3);
    REQUIRE(!e4.has_result());
    REQUIRE(e4.error() == std::vector<int>{1, 2, 3});
    REQUIRE(&e4.error()[0] == original_address2);

    E e5 = U{{1}};
    (void) e5;
    e5 = E{"something good"};
    REQUIRE(e5.has_result());
    REQUIRE(e5.result() == "something good");
}

TEST_CASE("[Expected] - on_success CR result")
{
    using E = Expected<std::string, int>;
    E success{"success"};
    int updated{0};
    success
        .on_success([&updated](const std::string& data) {
            REQUIRE(data == "success");
            updated = 1;
        })
        .on_error([&updated](const int& err) {
            (void) err;
            REQUIRE(false);
            updated = 0;
        });
    REQUIRE(updated == 1); // on_success called and on error not
}

TEST_CASE("[Expected] - on_success RVR result")
{
    using E = Expected<std::string, int>;
    E success{"a long string that goes in the heap"};
    const auto* addr{&success.result()[0]};
    int updated{0};
    success
        .on_success([&updated, addr](std::string&& data) {
            std::string n{std::move(data)};
            REQUIRE(addr == &n[0]);
            REQUIRE(n == "a long string that goes in the heap");
            updated = 1;
        })
        .on_error([&updated](const int& err) {
            (void) err;
            REQUIRE(false);
            updated = 0;
        });
    REQUIRE(updated == 1); // on_success called and on error not
}

TEST_CASE("[Expected] - on_error CR error")
{
    using E = Expected<std::string, std::vector<int>>;
    using U = Unexpected<std::vector<int>>;
    E success{"success"};
    REQUIRE(success.has_result());
    REQUIRE(success.result() == "success");

    E failure{U{{1, 2, 3}}};
    int updated = 0;
    failure
        .on_success([&updated](const std::string& data) {
            (void) data;
            REQUIRE(false);
            updated = 1;
        })
        .on_error([&updated](const std::vector<int>& err) {
            REQUIRE(err == std::vector<int>{1, 2, 3});
            updated = 0;
        });
    REQUIRE(updated == 0); // on_error called and on success not.
}

TEST_CASE("[Expected] - on_error RVR error")
{
    using E = Expected<std::string, std::vector<int>>;
    using U = Unexpected<std::vector<int>>;
    E success{"success"};
    REQUIRE(success.has_result());
    REQUIRE(success.result() == "success");

    E failure{U{{1, 2, 3}}};
    const auto* addr{&failure.error()[0]};
    int updated = 0;
    failure
        .on_success([&updated](const std::string& data) {
            (void) data;
            REQUIRE(false);
            updated = 1;
        })
        .on_error([&updated, addr](std::vector<int>&& err) {
            std::vector<int> n{std::move(err)};
            REQUIRE(n == std::vector<int>{1, 2, 3});
            REQUIRE(&n[0] == addr);
            updated = 0;
        });
    REQUIRE(updated == 0); // on_error called and on success not.
}

TEST_CASE("[Expected] - swap")
{
    using E = Expected<std::string, std::vector<int>>;
    using U = Unexpected<std::vector<int>>;

    SECTION("swapping 2 successful expecteds") {
        E s1{"a long string that goes in the heap"};
        // const auto* s1addr{&s1.result()[0]};
        REQUIRE(s1.has_result());
        REQUIRE(s1.result() == "a long string that goes in the heap");

        E s2{"another large string"};
        REQUIRE(s2.has_result());
        REQUIRE(s2.result() == "another large string");
        // const auto* s2addr{&s2.result()[0]};

        s1.swap(s2);
        REQUIRE(s1.has_result());
        REQUIRE(s2.has_result());

        REQUIRE(s1.result() == "another large string");
        REQUIRE(s2.result() == "a long string that goes in the heap");

        // const auto* s1newaddr{&s1.result()[0]};
        // const auto* s2newaddr{&s2.result()[0]};
        // REQUIRE(static_cast<const void*>(s1addr) == static_cast<const void*>(s2newaddr));
        // REQUIRE(static_cast<const void*>(s2addr) == static_cast<const void*>(s1newaddr));
    }

    SECTION("swapping two unsuccessful expecteds") {
        E u1{U{std::vector<int>{1, 2, 3}}};
        // const auto* u1addr{&u1.result()[0]};
        REQUIRE(!u1.has_result());
        REQUIRE(u1.error() == std::vector<int>{1, 2, 3});

        E u2{U{std::vector<int>{4, 5, 6}}};
        REQUIRE(!u2.has_result());
        REQUIRE(u2.error() == std::vector<int>{4, 5, 6});
        // const auto* u2addr{&u2.result()[0]};

        u1.swap(u2);
        REQUIRE(!u1.has_result());
        REQUIRE(!u2.has_result());
        REQUIRE(u1.error() == std::vector<int>{4, 5, 6});
        REQUIRE(u2.error() == std::vector<int>{1, 2, 3});

        // const auto* u1newaddr{&u1.result()[0]};
        // const auto* u2newaddr{&u2.result()[0]};
        // REQUIRE(static_cast<const void*>(u1addr) == static_cast<const void*>(u2newaddr));
        // REQUIRE(static_cast<const void*>(u2addr) == static_cast<const void*>(u1newaddr));
    }
}

TEST_CASE("[Expected] - if_all")
{
    bool updated{false};
    using E1 = Expected<std::string, int>;
    using E2 = Expected<std::vector<int>, int>;

    if_all(
        [&updated](const E1::result_t& r1, const E2::result_t& r2) {
            REQUIRE(r1 == "hola");
            REQUIRE(r2 == std::vector<int>{1, 2, 3});
            updated = true;
        },
        E1{"hola"},
        E2{std::vector<int>{1, 2, 3}}
    );
    REQUIRE(updated);

    using U = Unexpected<int>;
    updated = false;
    if_all(
        [&updated](const E1::result_t& r1, const E2::result_t& r2) {
            (void)r1;
            (void)r2;
            updated = true;
            REQUIRE(false);
        },
        E1{U{1}},
        E2{U{2}}
    );
    REQUIRE(!updated);
}

TEST_CASE("[Expected] - result_or") {
    using E = Expected<std::string, int>;
    using U = Unexpected<int>;

    E e1{"sarasa"};
    REQUIRE(e1.has_result());
    REQUIRE(e1.result_or("something else") == "sarasa");
    REQUIRE(e1.has_result());
    REQUIRE(e1.result() == "sarasa");

    E u1{U{5}};
    REQUIRE(!u1.has_result());
    REQUIRE(u1.result_or("something else") == "something else");

    // Now with more semantics.
    E e2{"sarasa"};
    REQUIRE(e2.has_result());
    auto res{std::move(e2).result_or("something else")};
    REQUIRE(res == "sarasa");
}

TEST_CASE("Expected - map", "[expected]")
{
    Expected<std::string, int> e1{"sarasa"};
    bool executed{false};
    bool executed2{false};
    bool executed3{false};
    auto m_res{
        e1.map([&executed](const std::string& r) {
            REQUIRE(r == "sarasa");
            executed = true;
            return Expected<int, char>{4};
        }).map([&executed2](int x) -> Expected<std::string, int> {
            REQUIRE(x == 4);
            executed2 = true;
            return Unexpected<int>{21};
        }).map([&executed3](const std::string&) -> Expected<bool, int> {
            executed3 = true;
            REQUIRE(false);
            return Unexpected<int>{0};
        })
    };

    REQUIRE(executed);
    REQUIRE(executed2);
    REQUIRE(!executed3);
    REQUIRE(!m_res.has_result());
}
