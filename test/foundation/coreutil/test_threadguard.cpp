#include <catch2/catch.hpp>

#include <splitio/foundation/coreutil/tguard.hpp>

#include <chrono>
#include <thread>

using splitio::foundation::coreutil::ThreadGuard;
using splitio::foundation::coreutil::policies::DetachOnDestruct;
using splitio::foundation::coreutil::policies::JoinOnDestruct;
// using splitio::foundation::coreutil::policies::AbortOnDestruct;


TEST_CASE("ThreadGuard::with_detach", "[ThreadGuard]")
{
    bool updated{false};
    {
        ThreadGuard<DetachOnDestruct> t1{[&updated]() {
            std::this_thread::sleep_for(std::chrono::milliseconds{500});
            updated = true;
        }};
    }

    std::this_thread::sleep_for(std::chrono::milliseconds{750});
    REQUIRE(updated);
}

TEST_CASE("ThreadGuard::with_join", "[ThreadGuard]")
{
    bool updated{false};
    {
        ThreadGuard<JoinOnDestruct> t1{[&updated]() {
            std::this_thread::sleep_for(std::chrono::milliseconds{500});
            updated = true;
        }};
    }
    REQUIRE(updated);
}

// This is not doable with catch as-is, we could try forking a new process and validating it's exit status
// TEST_CASE("ThreadGuard::with_abort", "[ThreadGuard]")
// {
//     bool updated{false};
//     try {
//         ThreadGuard<AbortOnDestruct> t1{[&updated]() {
//             std::this_thread::sleep_for(std::chrono::milliseconds{500});
//             updated = true;
//         }};
//     } catch (...) {
//         return;
//     }
// 
//     REQUIRE(false);
// }
