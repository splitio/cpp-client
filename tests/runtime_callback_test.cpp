// The ready callbacks of a runtime are user code. They run without an SDK lock held, so they may call
// back into the runtime, and a `stop` made from one of them must neither deadlock nor join its own thread.

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <utility>

#include "check.hpp"
#include "client_side/flavor.hpp"
#include "mock_server.hpp"
#include "runtime/flavor.hpp"
#include "runtime/runtime.hpp"
#include "server_config.hpp"
#include "server_side/flavor.hpp"
#include "watchdog.hpp"

using namespace std::chrono_literals;
using namespace split::runtime;

namespace {

const char kFlag[] =
    R"({"name":"f1","seed":7,"killed":false,"defaultTreatment":"off","trafficTypeName":"user","status":"ACTIVE",)"
    R"("changeNumber":5,"sets":[],"algo":2,"conditions":[{"conditionType":"ROLLOUT","label":"rule",)"
    R"("matcherGroup":{"combiner":"AND","matchers":[{"matcherType":"ALL_KEYS","negate":false}]},)"
    R"("partitions":[{"treatment":"on","size":100}]}]})";

// One flag, and memberships that name no segment.
class Backend {
public:
    Backend()
        : server_([](const split_test::Request& r) -> split_test::Response {
              const auto ends_with = [&](const std::string& suffix) {
                  return r.path.size() >= suffix.size() &&
                         r.path.compare(r.path.size() - suffix.size(), suffix.size(), suffix) == 0;
              };
              if (ends_with("/splitChanges")) {
                  const bool first = r.Param("since") == "-1";
                  const std::string flags = first ? std::string(kFlag) : std::string();
                  return {200, R"({"ff":{"d":[)" + flags + R"(],"s":)" + (first ? "-1" : "10") +
                                   R"(,"t":10},"rbs":{"d":[],"s":-1,"t":-1}})"};
              }
              if (r.raw_path.rfind("/api/memberships/", 0) == 0) return {200, R"({"ms":{"k":[]},"ls":{"k":[]}})"};
              return {200, ""};
          }) {}

    RuntimeConfig Config(std::shared_ptr<const Flavor> flavor) const {
        RuntimeConfig c = ServerRuntimeConfig("sdk-key-for-tests-1234");
        c.flavor = std::move(flavor);
        c.urls = ServiceUrls::FromSplitProxy(server_.Url());
        c.streaming_enabled = false;
        c.features_refresh_rate = 3'600'000ms;
        c.segments_refresh_rate = 3'600'000ms;
        c.impressions_refresh_rate = 3'600'000ms;
        c.events_push_rate = 3'600'000ms;
        c.metrics_refresh_rate = 3'600'000ms;
        return c;
    }

private:
    split_test::MockServer server_;
};

struct TempDirectory {
    std::filesystem::path path;
    TempDirectory() {
        static std::atomic<int> n{0};
        path =
            std::filesystem::temp_directory_path() /
            ("split-runtime-callback-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
             "-" + std::to_string(n++));
        std::filesystem::create_directories(path);
    }
    ~TempDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

RuntimeConfig CachedConfig(const Backend& backend, const TempDirectory& dir) {
    RuntimeConfig c = backend.Config(MakeClientSideFlavor("a"));
    CacheConfig cache;
    cache.directory = dir.path.string();
    c.cache = cache;
    return c;
}

// Runs a runtime to ready and stops it, which writes the cache.
void PopulateCache(const Backend& backend, const TempDirectory& dir) {
    Runtime first(CachedConfig(backend, dir));
    first.Start();
    CHECK(first.BlockUntilReady(10s));
    first.stop();
}

}  // namespace

SPLIT_TEST(runtime_ready_from_cache_callback_may_call_back_into_the_runtime_without_deadlock) {
    Backend backend;
    TempDirectory dir;
    PopulateCache(backend, dir);
    split_test::RunWithWatchdog("the ready-from-cache callback", 30s, [&] {
        Runtime runtime(CachedConfig(backend, dir));
        std::atomic<int> calls{0};
        std::atomic<bool> running{false};
        std::atomic<bool> from_cache{false};
        runtime.OnReadyFromCache([&] {
            ++calls;
            running = runtime.IsRunning();  // Takes the mutex that `Start` used to hold.
            from_cache = runtime.ReadyFromCache();
            (void)runtime.status();
            runtime.OnReady([] {});
        });
        runtime.Start();
        CHECK_EQ(calls.load(), 1);
        CHECK(running.load());
        CHECK(from_cache.load());
        CHECK(runtime.BlockUntilReady(10s));
        runtime.stop();
    });
}

SPLIT_TEST(runtime_stopped_by_its_ready_from_cache_callback_starts_no_threads) {
    Backend backend;
    TempDirectory dir;
    PopulateCache(backend, dir);
    split_test::RunWithWatchdog("a stop from the ready-from-cache callback", 30s, [&] {
        Runtime runtime(CachedConfig(backend, dir));
        std::atomic<int> calls{0};
        runtime.OnReadyFromCache([&] {
            ++calls;
            runtime.stop();
        });
        runtime.Start();
        CHECK_EQ(calls.load(), 1);
        CHECK(!runtime.IsRunning());
        CHECK(!runtime.BlockUntilReady(200ms));
        runtime.Start();  // A stopped runtime does not restart.
        CHECK(!runtime.IsRunning());
        runtime.stop();
    });
}

SPLIT_TEST(runtime_ready_callback_may_call_back_into_the_runtime_without_deadlock) {
    Backend backend;
    split_test::RunWithWatchdog("the ready callback", 30s, [&] {
        Runtime runtime(backend.Config(MakeServerSideFlavor()));
        std::atomic<bool> seen{false};
        std::atomic<bool> ready{false};
        runtime.OnReady([&] {
            ready = runtime.IsReady();
            (void)runtime.status();
            (void)runtime.IsRunning();
            (void)runtime.AddKey("b");
            seen = true;
        });
        runtime.Start();
        for (int i = 0; i < 1000 && !seen.load(); ++i) std::this_thread::sleep_for(10ms);
        CHECK(seen.load());
        CHECK(ready.load());
        runtime.stop();
    });
}

// `stop` on the sync thread cannot join that thread. It only requests the stop; the join happens in
// the next `stop` from another thread, or in the destructor.
SPLIT_TEST(runtime_stop_from_the_ready_callback_does_not_join_its_own_thread) {
    Backend backend;
    split_test::RunWithWatchdog("a stop from the ready callback", 30s, [&] {
        Runtime runtime(backend.Config(MakeServerSideFlavor()));
        std::atomic<bool> called{false};
        std::atomic<bool> stopped_result{true};
        std::atomic<bool> running_after{true};
        runtime.OnReady([&] {
            stopped_result = runtime.stop();
            running_after = runtime.IsRunning();
            called = true;
        });
        runtime.Start();
        for (int i = 0; i < 1000 && !called.load(); ++i) std::this_thread::sleep_for(10ms);
        CHECK(called.load());
        CHECK(!stopped_result.load());  // Nothing was flushed yet.
        CHECK(!running_after.load());
        CHECK(!runtime.Flush(100ms));
        CHECK(!runtime.AddKey("b"));
        // A later stop, from this thread, joins the sync thread and finishes cleanly, twice.
        CHECK(runtime.stop());
        CHECK(runtime.stop());
        CHECK(!runtime.IsRunning());
    });
}

// Without a later `stop`, the destructor does the join.
SPLIT_TEST(runtime_stopped_from_the_ready_callback_is_joined_by_its_destructor) {
    Backend backend;
    split_test::RunWithWatchdog("a destructor after a stop from the ready callback", 30s, [&] {
        std::atomic<bool> called{false};
        {
            Runtime runtime(backend.Config(MakeServerSideFlavor()));
            runtime.OnReady([&] {
                runtime.stop();
                called = true;
            });
            runtime.Start();
            for (int i = 0; i < 1000 && !called.load(); ++i) std::this_thread::sleep_for(10ms);
            CHECK(called.load());
        }
    });
}
