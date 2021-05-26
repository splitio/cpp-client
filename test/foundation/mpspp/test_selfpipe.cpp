#include <catch2/catch.hpp>

#include <chrono>
#include <splitio/foundation/mpspp/selfpipe.hpp>
#include <splitio/foundation/mpspp/fdtracker.hpp>
#include <splitio/foundation/mpspp/selectw.hpp>
#include <splitio/foundation/coreutil/tguard.hpp>

#include <thread>

TEST_CASE("MPSPP - SelfPipe", "[MPSPP]")
{
    using splitio::foundation::coreutil::ThreadGuard;
    using splitio::foundation::coreutil::policies::JoinOnDestruct;
    using splitio::foundation::mpspp::backend::SelectWrapper;
    using splitio::foundation::mpspp::FDTracker;
    using splitio::foundation::mpspp::internal::SelfPipe;
    using splitio::foundation::logging::Logger;
    using splitio::foundation::logging::Options;

    Logger logger{Options{}};
    SelectWrapper sw{logger};
    FDTracker fdt{logger};
    SelfPipe p;

    std::mutex called_mtx;
    int called{0};

    sw.update(p.read_handle(), true, false);

    SECTION("1 trigger -- 1 ack")
    {
        fdt.track(p.read_handle(), [&called, &called_mtx, &p](bool read, bool write) {
            std::lock_guard<std::mutex> l{called_mtx};
            REQUIRE(read);
            REQUIRE(!write);
            called++;
            p.ack();
        });

        ThreadGuard<JoinOnDestruct> sp_triggerer([&p]() {
            std::this_thread::sleep_for(std::chrono::milliseconds{500});
            p.trigger();
        });

        auto res{sw.poll(fdt, std::chrono::seconds{2})};
        REQUIRE(res == 1);
        REQUIRE(fdt.has_pending());
        auto popped{fdt.pop_pending()};
        popped->invoke_handler();
        REQUIRE(called == 1);

        res = sw.poll(fdt, std::chrono::milliseconds{100});
        REQUIRE(res == 0);
    }

    SECTION("1 trigger -- many acks make no harm")
    {
        fdt.track(p.read_handle(), [&called, &called_mtx, &p](bool read, bool write) {
            std::lock_guard<std::mutex> l{called_mtx};
            REQUIRE(read);
            REQUIRE(!write);
            called++;
            p.ack();
            p.ack();
            p.ack();
            p.ack();
            p.ack();
            p.ack();
        });

        ThreadGuard<JoinOnDestruct> sp_triggerer([&p]() {
            std::this_thread::sleep_for(std::chrono::milliseconds{500});
            p.trigger();
        });

        auto res{sw.poll(fdt, std::chrono::seconds{2})};
        REQUIRE(res == 1);
        REQUIRE(fdt.has_pending());
        auto popped{fdt.pop_pending()};
        popped->invoke_handler();
        REQUIRE(called == 1);

        res = sw.poll(fdt, std::chrono::milliseconds{100});
        REQUIRE(res == 0);
    }

    SECTION("many triggers -- one ack is enough")
    {
        fdt.track(p.read_handle(), [&called, &called_mtx, &p](bool read, bool write) {
            std::lock_guard<std::mutex> l{called_mtx};
            REQUIRE(read);
            REQUIRE(!write);
            called++;
            p.ack();
        });

        ThreadGuard<JoinOnDestruct> sp_triggerer([&p]() {
            std::this_thread::sleep_for(std::chrono::milliseconds{500});
            p.trigger();
            p.trigger();
            p.trigger();
            p.trigger();
            p.trigger();
            p.trigger();
        });

        std::this_thread::sleep_for(std::chrono::seconds{2});

        auto res{sw.poll(fdt, std::chrono::seconds{2})};
        REQUIRE(res == 1);
        REQUIRE(fdt.has_pending());
        auto popped{fdt.pop_pending()};
        popped->invoke_handler();
        REQUIRE(called == 1);

        res = sw.poll(fdt, std::chrono::milliseconds{100});
        REQUIRE(res == 0);
    }
}
