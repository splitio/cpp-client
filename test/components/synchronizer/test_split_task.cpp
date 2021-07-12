#include <chrono>
#include <memory>

#include <catch2/catch.hpp>

#include <splitio/foundation/backports/memory.hpp>
#include <splitio/foundation/logging/logging.hpp>
#include <splitio/foundation/logging/options.hpp>
#include <splitio/components/synchronizer/split_task.hpp>

using splitio::components::synchronizer::tasks::SplitRefreshPeriodicTask;
using splitio::foundation::logging::Logger;
using splitio::foundation::logging::Options;
using splitio::foundation::logging::LogLevel;

struct EventLoopMock
{
    using Submittable = std::function<void(EventLoopMock&)>;
    using TimerEventHandle = std::unique_ptr<int>;
    using TimerHandler = std::function<void()>;

    void submit(const Submittable& submittable)
    {
        submit_calls++;
        submittable(*this);
    }

    TimerEventHandle setup_timer(std::chrono::steady_clock::duration d, const TimerHandler& h, bool r)
    {
        setup_timer_calls++;
        REQUIRE(d == expected_duration);
        REQUIRE(r == expected_repeatable);
        h();
        return splitio::foundation::backports::make_unique<int>(123);
    }

    void teardown_timer(TimerEventHandle&& h)
    {
        teardown_timer_calls++;
        REQUIRE(*h == expected_handle);
    }

    int submit_calls{};
    int setup_timer_calls{};
    int teardown_timer_calls{};

    std::chrono::steady_clock::duration expected_duration{};
    bool expected_repeatable{};
    int expected_handle{};
};

struct SplitSyncMock
{
    void run()
    {
        run_calls++;
    }

    int run_calls{};
};

TEST_CASE("SplitRefreshTask", "[tasks]") //NOLINT
{
    Logger logger{Options{LogLevel::Info, ""}};

    auto loop{std::make_shared<EventLoopMock>()};
    loop->expected_duration = std::chrono::milliseconds{1500};
    loop->expected_repeatable = true;

    auto sync{std::make_shared<SplitSyncMock>()};

    SplitRefreshPeriodicTask<EventLoopMock, SplitSyncMock> sr{logger, loop, sync, std::chrono::milliseconds{1500}};
    sr.start();
    REQUIRE(loop->submit_calls == 1);
    REQUIRE(loop->setup_timer_calls == 1);
    REQUIRE(loop->teardown_timer_calls == 0);
    REQUIRE(sync->run_calls == 1);

    // call start() again. Nothing should be done.
    sr.start();
    REQUIRE(loop->submit_calls == 1);
    REQUIRE(loop->setup_timer_calls == 1);
    REQUIRE(loop->teardown_timer_calls == 0);
    REQUIRE(sync->run_calls == 1);

    loop->expected_handle = 123;
    sr.stop();
    REQUIRE(loop->submit_calls == 2);
    REQUIRE(loop->setup_timer_calls == 1);
    REQUIRE(loop->teardown_timer_calls == 1);
    REQUIRE(sync->run_calls == 1);

    // call stop() again. Nothing should be done.
    sr.stop();
    REQUIRE(loop->submit_calls == 2);
    REQUIRE(loop->setup_timer_calls == 1);
    REQUIRE(loop->teardown_timer_calls == 1);
    REQUIRE(sync->run_calls == 1);
}
