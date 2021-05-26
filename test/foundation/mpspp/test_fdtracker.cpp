#include <splitio/foundation/logging/options.hpp>
#include <splitio/foundation/mpspp/platform.hpp>
#include <splitio/foundation/mpspp/fdtracker.hpp>
#include <splitio/foundation/logging/logging.hpp>

#include <catch2/catch.hpp>

using splitio::foundation::mpspp::platform::Handle;
using splitio::foundation::logging::Logger;
using splitio::foundation::logging::Options;
using splitio::foundation::logging::LogLevel;
using splitio::foundation::mpspp::FDTracker;

TEST_CASE("MPSPP - FDTracker - Basic usage", "[MPSPP]")
{
    Logger logger{Options{LogLevel::Info, ""}};
    FDTracker fdt{logger};

    bool executed{false};
    fdt.track(1, [&executed](bool read, bool write) {
        REQUIRE(read);
        REQUIRE(write);
        executed = true;
    });

    auto handle123{fdt.track(123, [](bool, bool) {})};
    auto handle2{fdt.track(2, [](bool, bool) {})};
    auto handle7{fdt.track(7, [](bool, bool) {})};
    REQUIRE(fdt.highest_fd() == 123);

    fdt.set(1, true, true);
    REQUIRE(fdt.has_pending());

    auto popped{fdt.pop_pending()};
    REQUIRE(!fdt.has_pending());
    REQUIRE(popped->fd() == 1);
    popped->invoke_handler();
    REQUIRE(executed);

    fdt.untrack(std::move(handle123));
    REQUIRE(fdt.highest_fd() == 7);

    fdt.untrack(std::move(handle7));
    REQUIRE(fdt.highest_fd() == 2);
}

TEST_CASE("MPSPP - FDTracker - Iterators", "[MPSPP]")
{
    Logger logger{Options{LogLevel::Info, ""}};
    FDTracker fdt{logger};

    std::vector<Handle> seen_handles;
    for (size_t index{0}; index < 1000; index++) {
        fdt.track(static_cast<Handle>(index + 100), [](bool, bool) {});
    }

    SECTION("const iterator")
    {
        for (const auto& pair: fdt) {
            seen_handles.push_back(pair.first);
        }

        int inc{0};
        for (auto seen: seen_handles) {
            REQUIRE(seen == 100 + inc++);
        }
    }

    SECTION("non-const iterator")
    {
        for (auto& pair: fdt) {
            seen_handles.push_back(pair.first);
        }

        int inc{0};
        for (auto seen: seen_handles) {
            REQUIRE(seen == 100 + inc++);
        }
    }
}
