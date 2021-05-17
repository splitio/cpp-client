#include <catch2/catch.hpp>

#include <chrono>
#include <splitio/foundation/mpspp/clocks.hpp>

#include <thread>

TEST_CASE("MPSPP - Clocks - now & update", "[MPSPP]")
{
    using splitio::foundation::mpspp::detail::LoopClocks;
    using std::chrono::duration_cast;
    using std::chrono::milliseconds;
    using std::chrono::microseconds;
    using std::chrono::nanoseconds;
    using std::chrono::seconds;
    LoopClocks clocks{seconds{1000}, seconds{1}};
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
    using splitio::foundation::mpspp::detail::LoopClocks;
    using std::chrono::duration_cast;
    using std::chrono::milliseconds;
    using std::chrono::microseconds;
    using std::chrono::nanoseconds;
    using std::chrono::seconds;
    LoopClocks clocks{seconds{1000}, seconds{1}};

    clocks.refresh();
    // If a timer expires in 5 seconds we should wait 5 seconds.
    REQUIRE(clocks.calculate_times(clocks.steady_now() + std::chrono::seconds{5}) == std::chrono::seconds{5});
    // If a task already expired, we should not wait
    REQUIRE(clocks.calculate_times(clocks.steady_now() - std::chrono::seconds{1}) == std::chrono::steady_clock::duration::zero());
    // If a task has to wait less than the minimum supported by the I/O poll BE, we should wait that minimum.
    REQUIRE(clocks.calculate_times(clocks.steady_now() + std::chrono::milliseconds{500}) == std::chrono::seconds{1});
    // If the next timer expires in more than the max allowed (1000 in this test), it should be truncated to the max
    REQUIRE(clocks.calculate_times(clocks.steady_now() + std::chrono::seconds{2000}) == std::chrono::seconds{1000});
}

