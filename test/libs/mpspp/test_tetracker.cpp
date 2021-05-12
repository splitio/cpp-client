#include <catch2/catch.hpp>

#include <splitio/foundation/mpspp/tetracker.hpp>

#include <chrono>

TEST_CASE("MPSPP - TimerEventTracker", "[MPSPP]")
{
    using splitio::foundation::mpspp::TimerEventTracker;

    TimerEventTracker te;
    REQUIRE(!te.has_incoming());
    REQUIRE(!te.has_pending());
    REQUIRE(!te.next_expiration().has_result());
    REQUIRE(!te.pop_pending().has_result());

    auto now{std::chrono::steady_clock::now()};
    bool executed{false};
    te.track(now, std::chrono::seconds{1}, false, [&executed]() { executed = true; });
    REQUIRE(te.has_incoming());
    REQUIRE(!te.has_pending());

    auto next_exp{te.next_expiration()};
    REQUIRE(next_exp.result() == (now + std::chrono::seconds{1}));

    te.update_pending(now + std::chrono::milliseconds{500});
    REQUIRE(te.has_incoming());
    REQUIRE(!te.has_pending());

    te.update_pending(now + std::chrono::seconds{1});
    REQUIRE(!te.has_incoming());
    REQUIRE(te.has_pending());

    auto pending{te.pop_pending()};
    REQUIRE(pending.has_result());
    pending.result()->invoke_handler();
    REQUIRE(executed);
    REQUIRE(!te.has_incoming());
    REQUIRE(!te.has_pending());

    te.track(now, std::chrono::seconds{1}, false, [&executed]() { executed = true; });
    te.track(now, std::chrono::seconds{2}, false, [&executed]() { executed = true; });
    te.track(now, std::chrono::seconds{3}, false, [&executed]() { executed = true; });
    auto handle{te.track(now, std::chrono::seconds{4}, false, [&executed]() { executed = true; })};
    te.track(now, std::chrono::seconds{5}, false, [&executed]() { executed = true; });
    te.track(now, std::chrono::seconds{6}, false, [&executed]() { executed = true; });
    te.track(now, std::chrono::seconds{7}, false, [&executed]() { executed = true; });
    te.untrack(std::move(handle));

    size_t count{0};
    te.update_pending(now + std::chrono::milliseconds{7001});
    while (te.has_pending()) {
        auto popped{te.pop_pending()};
        REQUIRE(popped.has_result());
        REQUIRE(popped.result()->at() != now + std::chrono::seconds{4});
        count++;
    }
}
