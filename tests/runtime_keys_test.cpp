// A client-side runtime serving several matching keys: adding and removing them, their
// memberships, and what the streaming token asks for.

#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "check.hpp"
#include "client_side/flavor.hpp"
#include "client_side/key_registry.hpp"
#include "mock_server.hpp"
#include "runtime/flavor.hpp"
#include "runtime/runtime.hpp"
#include "server_config.hpp"
#include "server_side/flavor.hpp"

using namespace std::chrono_literals;
using namespace split::runtime;

namespace {

bool EndsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

template <typename Predicate>
bool WaitFor(Predicate done, std::chrono::milliseconds limit = 10s) {
    const auto give_up = std::chrono::steady_clock::now() + limit;
    while (!done()) {
        if (std::chrono::steady_clock::now() >= give_up) return false;
        std::this_thread::sleep_for(5ms);
    }
    return true;
}

// Serves no flags and the memberships of the keys it was told about. A key listed in `failures` answers
// 500 that many times before it works.
class KeysBackend {
public:
    KeysBackend()
        : server_([this](const split_test::Request& r) -> split_test::Response {
              if (EndsWith(r.path, "/splitChanges")) {
                  const bool first = r.Param("since") == "-1";
                  return {200, std::string(R"({"ff":{"d":[],"s":)") + (first ? "-1" : "10") +
                                   R"(,"t":10},"rbs":{"d":[],"s":-1,"t":-1}})"};
              }
              const std::string prefix = "/api/memberships/";
              if (r.raw_path.rfind(prefix, 0) != 0) return {200, ""};
              const std::string key = r.raw_path.substr(prefix.size());
              std::lock_guard<std::mutex> lock(mutex_);
              ++requests_[key];
              auto failing = failures_.find(key);
              if (failing != failures_.end() && failing->second > 0) {
                  --failing->second;
                  return {500, "{}"};
              }
              return {200, R"({"ms":{"k":[{"n":"in_)" + key + R"("}]},"ls":{"k":[]}})"};
          }) {}

    void FailTimes(const std::string& key, int times) {
        std::lock_guard<std::mutex> lock(mutex_);
        failures_[key] = times;
    }

    int Requests(const std::string& key) {
        std::lock_guard<std::mutex> lock(mutex_);
        return requests_[key];
    }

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
    std::mutex mutex_;
    std::map<std::string, int> failures_;
    std::map<std::string, int> requests_;
    // Declared last: members are destroyed in reverse order, so the server stops its handler threads
    // before the state the handler reads is destroyed.
    split_test::MockServer server_;
};

}  // namespace

SPLIT_TEST(key_registry_serves_the_bootstrap_key_and_the_ones_added) {
    KeyRegistry keys("first");
    CHECK(keys.Contains("first"));
    CHECK(!keys.Contains("second"));
    const std::uint64_t v0 = keys.version();

    CHECK(keys.Add("second"));
    CHECK(!keys.Add("second"));
    CHECK(!keys.Add("first"));
    CHECK(keys.version() != v0);
    CHECK((keys.Keys() == std::vector<std::string>{"first", "second"}));

    const std::uint64_t v1 = keys.version();
    CHECK(!keys.Remove("first"));
    CHECK(!keys.Remove("unknown"));
    CHECK(keys.version() == v1);
    CHECK(keys.Remove("second"));
    CHECK(keys.version() != v1);
    CHECK(!keys.Contains("second"));
    CHECK((keys.Keys() == std::vector<std::string>{"first"}));
}

SPLIT_TEST(key_registry_retires_and_readds_bootstrap) {
    KeyRegistry keys("first");
    CHECK(keys.Add("second"));
    CHECK(keys.Retire("first"));
    CHECK(!keys.Contains("first"));
    CHECK((keys.Keys() == std::vector<std::string>{"second"}));
    CHECK(!keys.Retire("first"));
    CHECK(keys.Add("first"));
    CHECK(keys.Contains("first"));
    CHECK((keys.Keys() == std::vector<std::string>{"first", "second"}));
}

// No cap on the number of keys, as in the JavaScript and Dart client-side SDKs.
SPLIT_TEST(key_registry_has_no_limit) {
    constexpr std::size_t kMany = 250;
    KeyRegistry keys("k0");
    for (std::size_t i = 1; i < kMany; ++i) CHECK(keys.Add("k" + std::to_string(i)));
    CHECK(keys.Add("one-more"));
    CHECK_EQ(keys.Keys().size(), kMany + 1);
    CHECK(!keys.Add("k5"));
    CHECK(keys.Remove("k5"));
    CHECK(!keys.Contains("k5"));
    CHECK(keys.Add("k5"));
    CHECK_EQ(keys.Keys().size(), kMany + 1);
}

SPLIT_TEST(client_flavor_serves_and_authenticates_for_every_key_of_its_registry) {
    const auto flavor = MakeClientSideFlavor("a");
    CHECK(flavor->Serves("a"));
    CHECK(!flavor->Serves("b"));
    CHECK_EQ(flavor->CacheIdentity(), std::string("a"));
    Query query;
    flavor->AddAuthQuery(query);
    CHECK((query == Query{{"users", "a"}}));
}

SPLIT_TEST(runtime_adds_a_key_and_fetches_its_memberships_in_the_background) {
    KeysBackend backend;
    const auto flavor = MakeClientSideFlavor("a");
    Runtime runtime(backend.Config(flavor));
    std::mutex mutex;
    std::vector<std::string> loaded;
    runtime.OnMembershipsLoaded([&](const std::string& key) {
        std::lock_guard<std::mutex> lock(mutex);
        loaded.push_back(key);
    });
    runtime.Start();
    CHECK(runtime.BlockUntilReady(10s));
    CHECK(runtime.snapshot()->SegmentContains("in_a", "a"));
    CHECK(!flavor->Serves("b"));

    CHECK(runtime.AddKey("b"));
    CHECK(flavor->Serves("b"));
    CHECK(WaitFor([&] { return runtime.snapshot()->MembershipsLoaded("b"); }));
    CHECK(runtime.snapshot()->SegmentContains("in_b", "b"));
    CHECK(!runtime.snapshot()->SegmentContains("in_a", "b"));
    CHECK(runtime.snapshot()->SegmentContains("in_a", "a"));
    {
        std::lock_guard<std::mutex> lock(mutex);
        CHECK((loaded == std::vector<std::string>{"a", "b"}));
    }
    Query query;
    flavor->AddAuthQuery(query);
    CHECK((query == Query{{"users", "a"}, {"users", "b"}}));

    // Adding again, or adding the first key, changes nothing.
    CHECK(!runtime.AddKey("b"));
    CHECK(!runtime.AddKey("a"));

    CHECK(runtime.RetireKey("a"));
    CHECK(!flavor->Serves("a"));
    CHECK(!runtime.snapshot()->MembershipsLoaded("a"));
    CHECK(!runtime.RetireKey("a"));
    CHECK(runtime.AddKey("a"));
    CHECK(WaitFor([&] { return runtime.snapshot()->MembershipsLoaded("a"); }));
    CHECK(runtime.snapshot()->SegmentContains("in_a", "a"));

    CHECK(runtime.RemoveKey("b"));
    CHECK(!flavor->Serves("b"));
    CHECK(!runtime.snapshot()->MembershipsLoaded("b"));
    CHECK(!runtime.RemoveKey("b"));
    CHECK(!runtime.RemoveKey("a"));
    CHECK(runtime.snapshot()->SegmentContains("in_a", "a"));
    runtime.stop();
}

SPLIT_TEST(runtime_retries_the_memberships_of_a_key_that_failed_until_they_arrive) {
    KeysBackend backend;
    backend.FailTimes("slow", 2);
    Runtime runtime(backend.Config(MakeClientSideFlavor("a")));
    runtime.Start();
    CHECK(runtime.BlockUntilReady(10s));
    CHECK(runtime.AddKey("slow"));
    CHECK(WaitFor([&] { return runtime.snapshot()->MembershipsLoaded("slow"); }, 30s));
    CHECK(backend.Requests("slow") >= 3);
    // The key that was ready all along did not wait for it.
    CHECK(runtime.snapshot()->SegmentContains("in_a", "a"));
    runtime.stop();
}

SPLIT_TEST(runtime_refuses_keys_when_it_cannot_serve_them) {
    KeysBackend backend;
    Runtime server(backend.Config(MakeServerSideFlavor()));
    server.Start();
    CHECK(server.BlockUntilReady(10s));
    CHECK(!server.AddKey("b"));
    CHECK(!server.RemoveKey("b"));
    server.stop();

    Runtime client(backend.Config(MakeClientSideFlavor("a")));
    CHECK(!client.AddKey("b"));  // Not started.
    client.Start();
    CHECK(client.BlockUntilReady(10s));
    client.stop();
    CHECK(!client.AddKey("b"));  // Stopped.
}

SPLIT_TEST(runtime_stops_promptly_while_a_key_is_still_failing) {
    KeysBackend backend;
    backend.FailTimes("never", 1'000'000);
    Runtime runtime(backend.Config(MakeClientSideFlavor("a")));
    runtime.Start();
    CHECK(runtime.BlockUntilReady(10s));
    CHECK(runtime.AddKey("never"));
    CHECK(WaitFor([&] { return backend.Requests("never") >= 1; }));
    const auto begin = std::chrono::steady_clock::now();
    runtime.stop();
    CHECK(std::chrono::steady_clock::now() - begin < 10s);
}
