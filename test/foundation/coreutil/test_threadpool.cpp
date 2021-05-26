#include <catch2/catch.hpp>

#include <splitio/foundation/coreutil/threadpool.hpp>

#include <string>
#include <vector>
#include <cstdint>
#include <cstring>
#include <thread>
#include <chrono>
#include <array>
#include <mutex>

using splitio::foundation::coreutil::ThreadPool;
using splitio::foundation::coreutil::policies::DetachOnDestruct;
using splitio::foundation::coreutil::policies::JoinOnDestruct;

TEST_CASE("Threadpool::Basic usage", "[Threadpool]") {
    ThreadPool<> tp{5};

    std::array<bool, 10> updated;
    std::mutex update_guard;
    updated.fill(false);
    for (size_t i{0}; i < updated.size(); i++) {
        tp.submit([&updated, &update_guard, i]() {
            std::this_thread::sleep_for(std::chrono::seconds{1});
            {
                std::lock_guard<std::mutex> l{update_guard};
                updated[i] = true;
            }
        });
    }
    std::this_thread::sleep_for(std::chrono::milliseconds{1500});
    {
        std::lock_guard<std::mutex> l{update_guard};
        REQUIRE(updated == std::array<bool, 10>{true, true, true, true, true, false, false, false, false, false});
    }

    tp.join();
    {
        std::lock_guard<std::mutex> l{update_guard};
        REQUIRE(updated == std::array<bool, 10>{true, true, true, true, true, true, true, true, true, true});
    }
}

TEST_CASE("Threadpool::Test not joining doesn't crash with detach policy", "[Threadpool]") {
    ThreadPool<DetachOnDestruct> tp{1};
    for (size_t i{0}; i < 10; i++) {
        tp.submit([]() { std::this_thread::sleep_for(std::chrono::seconds{1}); });
    }
}

TEST_CASE("Threadpool::Test not joining doesn't crash with join policy", "[Threadpool]") {
    ThreadPool<JoinOnDestruct> tp{5};
    for (size_t i{0}; i < 10; i++) {
        tp.submit([]() { std::this_thread::sleep_for(std::chrono::seconds{1}); });
    }
}

