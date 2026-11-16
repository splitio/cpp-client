#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "check.hpp"
#include "client_side/flavor.hpp"
#include "server_side/flavor.hpp"
#include "server_config.hpp"
#include "mock_server.hpp"
#include "runtime/config.hpp"
#include "runtime/flavor.hpp"
#include "runtime/runtime.hpp"

using namespace split::runtime;
using split::core::ImpressionsMode;
using split_test::MockServer;
using split_test::Request;
using split_test::Response;

namespace {

// A configuration whose every rate is zero or negative.
RuntimeConfig NonPositive(std::shared_ptr<const Flavor> flavor, std::vector<std::string>* warnings = nullptr) {
    RuntimeConfig c = ServerRuntimeConfig("sdk-key-for-tests-1234");
    c.flavor = std::move(flavor);
    c.features_refresh_rate = Millis(0);
    c.segments_refresh_rate = Millis(-5);
    c.impressions_refresh_rate = Millis(0);
    c.events_push_rate = Millis(-1);
    c.metrics_refresh_rate = Millis(0);
    c.impressions_count_refresh_rate = Millis(-1000);
    c.unique_keys_refresh_rate = Millis(0);
    c.unique_keys_clear_rate = Millis(-1);
    if (warnings) {
        c.logger = Logger([warnings](LogLevel level, const std::string& m) {
            if (level == LogLevel::kWarning) warnings->push_back(m);
        });
    }
    return c;
}

}  // namespace

SPLIT_TEST(rates_non_positive_values_fall_back_to_the_documented_defaults) {
    std::vector<std::string> warnings;
    RuntimeConfig server = NonPositive(MakeServerSideFlavor(), &warnings);
    server.NormalizeRates();
    CHECK(server.features_refresh_rate == Millis(60'000));
    CHECK(server.segments_refresh_rate == Millis(60'000));
    CHECK(server.impressions_refresh_rate == Millis(300'000));
    CHECK(server.events_push_rate == Millis(10'000));
    CHECK(server.metrics_refresh_rate == Millis(3'600'000));
    CHECK(server.impressions_count_refresh_rate == Millis(30 * 60'000));
    CHECK(server.unique_keys_refresh_rate == Millis(15 * 60'000));
    CHECK(server.unique_keys_clear_rate == Millis(24 * 3'600'000));
    CHECK_EQ(warnings.size(), static_cast<std::size_t>(8));

    // The client-side SDK polls every 60 s by default; the debug mode sends impressions every 60 s.
    RuntimeConfig client = NonPositive(MakeClientSideFlavor("dev"));
    client.impressions_mode = ImpressionsMode::kDebug;
    client.NormalizeRates();
    CHECK(client.features_refresh_rate == Millis(60'000));
    CHECK(client.segments_refresh_rate == Millis(60'000));
    CHECK(client.impressions_refresh_rate == Millis(60'000));
}

SPLIT_TEST(rates_positive_values_are_kept_and_the_client_side_has_no_minimum) {
    for (const auto& flavor : {MakeServerSideFlavor(), MakeClientSideFlavor("dev")}) {
        RuntimeConfig c = ServerRuntimeConfig("sdk-key-for-tests-1234");
        c.flavor = flavor;
        c.features_refresh_rate = Millis(5'000);
        c.segments_refresh_rate = Millis(1);
        c.impressions_refresh_rate = Millis(2'000);
        c.events_push_rate = Millis(500);
        std::vector<std::string> warnings;
        c.logger = Logger([&](LogLevel level, const std::string& m) {
            if (level == LogLevel::kWarning) warnings.push_back(m);
        });
        c.NormalizeRates();
        CHECK(c.features_refresh_rate == Millis(5'000));
        CHECK(c.segments_refresh_rate == Millis(1));
        CHECK(c.impressions_refresh_rate == Millis(2'000));
        CHECK(c.events_push_rate == Millis(500));
        CHECK(warnings.empty());
    }
}

SPLIT_TEST(rates_impressions_minimum_applies_to_the_server_side_only) {
    const auto server = MakeServerSideFlavor();
    const auto client = MakeClientSideFlavor("dev");
    using R = RuntimeConfig;
    // Server-side: 1 s (debug) and 60 s (optimized, none) minimums; non-positive picks the default.
    CHECK(R::SanitizeImpressionsRefreshRate(ImpressionsMode::kOptimized, Millis(1'000), *server) == Millis(60'000));
    CHECK(R::SanitizeImpressionsRefreshRate(ImpressionsMode::kDebug, Millis(10), *server) == Millis(1'000));
    CHECK(R::SanitizeImpressionsRefreshRate(ImpressionsMode::kOptimized, Millis(0), *server) == Millis(300'000));
    CHECK(R::SanitizeImpressionsRefreshRate(ImpressionsMode::kDebug, Millis(-1), *server) == Millis(60'000));
    CHECK(R::SanitizeImpressionsRefreshRate(ImpressionsMode::kOptimized, std::nullopt, *server) == Millis(300'000));
    CHECK(R::SanitizeImpressionsRefreshRate(ImpressionsMode::kOptimized, Millis(1'000)) == Millis(60'000));
    // Client-side: any positive period is kept; non-positive picks the default.
    CHECK(R::SanitizeImpressionsRefreshRate(ImpressionsMode::kOptimized, Millis(1'000), *client) == Millis(1'000));
    CHECK(R::SanitizeImpressionsRefreshRate(ImpressionsMode::kDebug, Millis(10), *client) == Millis(10));
    CHECK(R::SanitizeImpressionsRefreshRate(ImpressionsMode::kOptimized, Millis(0), *client) == Millis(300'000));
    CHECK(R::SanitizeImpressionsRefreshRate(ImpressionsMode::kDebug, std::nullopt, *client) == Millis(60'000));
}

// A zero period must not turn into a busy loop: with every rate zero or negative the runtime fetches
// flags once and sends nothing periodically.
SPLIT_TEST(rates_runtime_with_zero_periods_does_not_spin) {
    std::atomic<int> gets{0};
    std::atomic<int> posts{0};
    MockServer server([&](const Request& r) {
        if (r.method == "GET") {
            ++gets;
            return Response{200, R"({"ff":{"d":[],"s":1,"t":1},"rbs":{"d":[],"s":-1,"t":-1}})"};
        }
        if (r.path.find("/metrics/config") == std::string::npos) ++posts;
        return Response{200, ""};
    });
    RuntimeConfig c = NonPositive(MakeServerSideFlavor());
    c.urls = ServiceUrls::FromSplitProxy(server.Url());
    c.streaming_enabled = false;
    Runtime rt(c);
    rt.Start();
    CHECK(rt.BlockUntilReady(Millis(5000)));
    const int after_sync = gets.load();
    std::this_thread::sleep_for(Millis(500));
    CHECK_EQ(gets.load(), after_sync);
    CHECK_EQ(posts.load(), 0);
    CHECK(rt.config().features_refresh_rate == Millis(60'000));
    rt.stop();
}
