#include <catch2/catch.hpp>

#include <chrono>
#include <splitio/foundation/mpspp/event.hpp>

TEST_CASE("MPSPP - FileDescriptorEvent", "[MPSPP]")
{
    using splitio::foundation::mpspp::FileDescriptorEvent;
    bool executed{false};
    FileDescriptorEvent e1{123, [&executed](bool read, bool write) {
        executed = true;
        REQUIRE(read);
        REQUIRE(write);
    }};
    REQUIRE(e1.fd() == 123);
    
    e1.set_status(true, true);
    REQUIRE(e1.is_ready_to_read());
    REQUIRE(e1.is_ready_to_write());

    e1.set_pending_status(true);
    REQUIRE(e1.is_pending());

    e1.invoke_handler();
    REQUIRE(executed);
}

TEST_CASE("MPSPP - TimerEvent", "[MPSPP]")
{
    using splitio::foundation::mpspp::TimerEvent;
    bool executed{false};
    auto now{std::chrono::steady_clock::now()};
    TimerEvent e1{now, std::chrono::seconds{1}, false, [&executed]() {
        executed = true;
    }};
    REQUIRE(e1.at() == now + std::chrono::seconds{1});
    REQUIRE(!e1.repeatable());

    e1.set_pending_status(true);
       REQUIRE(e1.is_pending());

    e1.invoke_handler();
    REQUIRE(executed);

    TimerEvent e2{now, std::chrono::seconds{1}, true, [&executed]() {
        executed = true;
    }};
    REQUIRE(e2.repeatable());
    REQUIRE(e2.at() == now + std::chrono::seconds{1});
    e2.regenerate();
    REQUIRE(e2.at() == now + std::chrono::seconds{2});
    e2.regenerate();
    REQUIRE(e2.at() == now + std::chrono::seconds{3});


}
