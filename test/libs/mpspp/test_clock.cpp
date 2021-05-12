#include <catch2/catch.hpp>

#include <chrono>
#include <splitio/foundation/mpspp/clocks.hpp>

#include <thread>

TEST_CASE("MPSPP - Clocks - now & update", "[MPSPP]")
{
    using splitio::foundation::mpspp::detail::Clocks;
    using std::chrono::duration_cast;
    using std::chrono::milliseconds;
    using std::chrono::microseconds;
    using std::chrono::nanoseconds;
    using std::chrono::seconds;
    Clocks clocks{seconds{1000}, seconds{1}};
    auto system_now{std::chrono::system_clock::now()};
    auto steady_now{std::chrono::steady_clock::now()};
    REQUIRE(duration_cast<milliseconds>(system_now - clocks.realtime_now()).count() <= std::chrono::microseconds{1}.count());
    REQUIRE(duration_cast<milliseconds>(steady_now - clocks.steady_now()).count() <= std::chrono::milliseconds{1}.count());

    std::this_thread::sleep_for(std::chrono::milliseconds{100});
    system_now = std::chrono::system_clock::now();
    steady_now = std::chrono::steady_clock::now();
    REQUIRE(duration_cast<milliseconds>(system_now - clocks.realtime_now()).count() >= std::chrono::milliseconds{100}.count());
    REQUIRE(duration_cast<milliseconds>(steady_now - clocks.steady_now()).count() >= std::chrono::milliseconds{100}.count());
    REQUIRE(duration_cast<milliseconds>(system_now - clocks.realtime_now()).count() <= std::chrono::milliseconds{200}.count());
    REQUIRE(duration_cast<milliseconds>(steady_now - clocks.steady_now()).count() <= std::chrono::milliseconds{200}.count());

    clocks.refresh();
    system_now = std::chrono::system_clock::now();
    steady_now = std::chrono::steady_clock::now();
    REQUIRE(duration_cast<milliseconds>(system_now - clocks.realtime_now()).count() <= std::chrono::milliseconds{1}.count());
    REQUIRE(duration_cast<milliseconds>(steady_now - clocks.steady_now()).count() <= std::chrono::milliseconds{1}.count());
}

TEST_CASE("MPSPP - Clocks - calculate_times", "[MPSPP]")
{
    using splitio::foundation::mpspp::detail::Clocks;
    using std::chrono::duration_cast;
    using std::chrono::milliseconds;
    using std::chrono::microseconds;
    using std::chrono::nanoseconds;
    using std::chrono::seconds;
    Clocks clocks{seconds{1000}, seconds{1}};
    REQUIRE(false); 
    // TODO(mredolatti)
}

