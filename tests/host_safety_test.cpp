// Host-protection tests: whatever the application passes in, and whatever its callbacks do, the
// SDK must neither throw out of the evaluation and tracking calls, nor crash, nor hang the caller.
// Everything here runs in localhost mode (no network).
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "check.hpp"
#include "core/json.hpp"
#include "mock_server.hpp"
#include "split/client_side.hpp"
#include "split/server_side.hpp"

using namespace std::chrono_literals;
using split::core::Json;

namespace {

// The evaluation calls take attributes and options by reference. These loops also feed the "none" case, so a null
// pointer becomes an empty value, which the SDK treats as none. The private details call keeps its pointers.
const split::Attributes& Ref(const split::Attributes* attributes) {
    static const split::Attributes none;
    return attributes ? *attributes : none;
}
const split::EvaluationOptions& Ref(const split::EvaluationOptions* options) {
    static const split::EvaluationOptions none;
    return options ? *options : none;
}

Json MakeFlag(const std::string& name, const std::string& treatment, const std::vector<std::string>& sets) {
    return Json{
        {"trafficTypeName", "user"},
        {"name", name},
        {"trafficAllocation", 100},
        {"trafficAllocationSeed", 1},
        {"seed", 1},
        {"status", "ACTIVE"},
        {"killed", false},
        {"defaultTreatment", "off"},
        {"changeNumber", 10},
        {"algo", 2},
        {"configurations", {{"on", "{\"color\":\"blue\"}"}}},
        {"sets", sets},
        {"impressionsDisabled", false},
        {"prerequisites", Json::array()},
        {"conditions", Json::array({Json{{"conditionType", "ROLLOUT"},
                                         {"matcherGroup",
                                          {{"combiner", "AND"},
                                           {"matchers", Json::array({Json{{"keySelector", {{"trafficType", "user"}}},
                                                                          {"matcherType", "ALL_KEYS"},
                                                                          {"negate", false}}})}}},
                                         {"partitions", Json::array({Json{{"treatment", treatment}, {"size", 100}},
                                                                     Json{{"treatment", "off"}, {"size", 0}}})},
                                         {"label", "default rule"}}})}};
}

std::filesystem::path MakeTempDir() {
    static std::atomic<int> n{0};
    auto dir = std::filesystem::temp_directory_path() /
               ("split-host-safety-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                "-" + std::to_string(n++));
    std::filesystem::create_directories(dir);
    return dir;
}

split::server_side::Config MakeLocalhostConfig() {
    const auto dir = MakeTempDir();
    const Json flags{
        {"ff",
         {{"d", Json::array({MakeFlag("f1", "on", {"s1"}), MakeFlag("f2", "off", {"s2"})})}, {"s", -1}, {"t", 10}}},
        {"rbs", {{"d", Json::array()}, {"s", -1}, {"t", -1}}}};
    std::ofstream(dir / "flags.json") << flags.dump();
    split::server_side::Config config;
    config.set_split_file((dir / "flags.json").string());
    config.set_segment_directory(dir.string());
    config.set_logger([](split::LogLevel, const std::string&) {});
    return config;
}

split::server_side::SplitFactory ReadyLocalhost(const split::server_side::Config& config) {
    split::server_side::SplitFactory factory("localhost", config);
    split_test::AwaitReady(factory, 5s);
    return factory;
}

// Runs `body`; true when it let an exception out.
template <typename F>
bool Throws(F&& body) {
    try {
        body();
        return false;
    } catch (...) {
        return true;
    }
}

// A loopback service for the client-side SDK: flag f1 evaluates to "on", the key is in no segment.
struct DeviceService {
    std::unique_ptr<split_test::MockServer> server;

    DeviceService() {
        server = std::make_unique<split_test::MockServer>([](const split_test::Request& r) -> split_test::Response {
            if (r.path.find("/splitChanges") != std::string::npos) {
                return {200, Json{{"ff", {{"d", Json::array({MakeFlag("f1", "on", {"s1"})})}, {"s", 10}, {"t", 10}}},
                                  {"rbs", {{"d", Json::array()}, {"s", -1}, {"t", -1}}}}
                                 .dump()};
            }
            if (r.path.find("/memberships/") != std::string::npos) {
                return {
                    200,
                    Json{{"ms", {{"k", Json::array()}, {"cn", 1}}}, {"ls", {{"k", Json::array()}, {"cn", 1}}}}.dump()};
            }
            return {200, ""};
        });
    }

    split::client_side::Config Config() const {
        split::client_side::Config config;
        config.set_split_proxy(server->Url());
        config.set_streaming_enabled(false);
        config.set_logger([](split::LogLevel, const std::string&) {});
        return config;
    }
};

split::client_side::SplitFactory ReadyFactory(const DeviceService& service) {
    split::client_side::SplitFactory factory("device-sdk-key", split::Key("dev-1"), service.Config());
    split_test::AwaitReady(factory, 10s);
    return factory;
}

// Strings an application can hand over by mistake or on purpose.
std::vector<std::string> HostileStrings() {
    return {"",
            " ",
            std::string(1, '\0'),
            std::string("a\0b", 3),
            "\xff\xfe\xfd",
            "\xc3\x28",
            std::string(300, 'k'),
            std::string(1 << 20, 'x'),
            "f1\n",
            "{\"json\":true}",
            "%s%n%x",
            "../../etc/passwd"};
}

split::Attributes HostileAttributes() {
    split::Attributes a;
    a[""] = std::string("empty name");
    a[std::string("nul\0name", 8)] = std::int64_t(1);
    a["nan"] = std::nan("");
    a["inf"] = std::numeric_limits<double>::infinity();
    a["min"] = std::numeric_limits<std::int64_t>::min();
    a["max"] = std::numeric_limits<std::int64_t>::max();
    a["null"] = nullptr;
    a["big"] = std::string(1 << 20, 'z');
    a["list"] = std::vector<std::string>(5000, "item");
    a["bad_utf8"] = std::string("\xff\xfe");
    for (int i = 0; i < 2000; ++i) a["k" + std::to_string(i)] = std::int64_t(i);
    return a;
}

}  // namespace

SPLIT_TEST(host_hostile_input_never_throws_from_evaluation) {
    auto factory = ReadyLocalhost(MakeLocalhostConfig());
    auto client = factory.client();
    const auto attributes = HostileAttributes();
    split::EvaluationOptions options;
    options.properties =
        split::Properties{{"", std::string("x")}, {"nan", std::nan("")}, {"big", std::string(1 << 20, 'p')}};
    int thrown = 0;
    for (const auto& text : HostileStrings()) {
        const split::Attributes* const attribute_choices[] = {nullptr, &attributes};
        for (const split::Attributes* attrs : attribute_choices) {
            const split::EvaluationOptions* const option_choices[] = {nullptr, &options};
            for (const split::EvaluationOptions* opts : option_choices) {
                const split::Key as_key(text);
                const split::Key with_bucket(text, text);
                thrown += Throws([&] { client.GetTreatment(as_key, "f1", Ref(attrs), Ref(opts)); });
                thrown += Throws([&] { client.GetTreatment(with_bucket, text, Ref(attrs), Ref(opts)); });
                thrown += Throws([&] { client.GetTreatmentWithConfig("user-1", text, Ref(attrs), Ref(opts)); });
                thrown += Throws([&] { split::detail::DetailsAccess::Get(client, as_key, text, attrs, opts); });
                thrown += Throws([&] { client.GetTreatments(as_key, {text, "f1", "f1"}, Ref(attrs), Ref(opts)); });
                thrown += Throws([&] { client.GetTreatmentsWithConfig(as_key, {text}, Ref(attrs), Ref(opts)); });
                thrown += Throws([&] { client.GetTreatmentsByFlagSet(as_key, text, Ref(attrs), Ref(opts)); });
                thrown += Throws([&] { client.GetTreatmentsByFlagSets(as_key, {text, "s1"}, Ref(attrs), Ref(opts)); });
                thrown += Throws([&] { client.GetTreatmentsWithConfigByFlagSet(as_key, text, Ref(attrs), Ref(opts)); });
                thrown +=
                    Throws([&] { client.GetTreatmentsWithConfigByFlagSets(as_key, {text}, Ref(attrs), Ref(opts)); });
            }
        }
        thrown += Throws([&] { client.Track(text, text, text, 1.0); });
        thrown += Throws([&] { client.Track("user-1", "user", "checkout", std::nan("")); });
    }
    CHECK_EQ(thrown, 0);
    // The SDK still evaluates correctly afterwards.
    CHECK_EQ(client.GetTreatment("user-1", "f1"), "on");
    factory.Destroy();
}

SPLIT_TEST(host_large_flag_lists_are_handled) {
    auto factory = ReadyLocalhost(MakeLocalhostConfig());
    auto client = factory.client();
    std::vector<std::string> many;
    for (int i = 0; i < 20000; ++i) many.push_back(i % 2 ? "f1" : "flag-" + std::to_string(i));
    bool thrown = Throws([&] { client.GetTreatments("user-1", many); });
    thrown |= Throws([&] { client.GetTreatmentsWithConfig("user-1", many); });
    CHECK(!thrown);
    std::vector<std::string> sets(5000, "s1");
    CHECK(!Throws([&] { client.GetTreatmentsByFlagSets("user-1", sets); }));
    factory.Destroy();
}

SPLIT_TEST(host_every_method_is_safe_after_destroy) {
    auto factory = ReadyLocalhost(MakeLocalhostConfig());
    auto client = factory.client();
    auto manager = factory.manager();
    factory.Destroy();
    int thrown = 0;
    thrown += Throws([&] { client.GetTreatment("user-1", "f1"); });
    thrown += Throws([&] { client.GetTreatmentWithConfig("user-1", "f1"); });
    thrown += Throws([&] { split::detail::DetailsAccess::Get(client, "user-1", "f1"); });
    thrown += Throws([&] { client.GetTreatments("user-1", {"f1"}); });
    thrown += Throws([&] { client.GetTreatmentsWithConfig("user-1", {"f1"}); });
    thrown += Throws([&] { client.GetTreatmentsByFlagSet("user-1", "s1"); });
    thrown += Throws([&] { client.GetTreatmentsByFlagSets("user-1", {"s1"}); });
    thrown += Throws([&] { client.GetTreatmentsWithConfigByFlagSet("user-1", "s1"); });
    thrown += Throws([&] { client.GetTreatmentsWithConfigByFlagSets("user-1", {"s1"}); });
    thrown += Throws([&] { client.Track("user-1", "user", "e"); });
    thrown += Throws([&] { client.Flush(100ms); });
    thrown += Throws([&] { client.On(split::SdkEvent::kSdkUpdate, [](auto, auto) {}); });
    thrown += Throws([&] { client.Destroy(); });
    thrown += Throws([&] { manager.Names(); });
    thrown += Throws([&] { manager.Splits(); });
    thrown += Throws([&] { manager.Split("f1"); });
    thrown += Throws([&] { factory.status(); });
    thrown += Throws([&] { factory.IsReady(); });
    thrown += Throws([&] { factory.IsDestroyed(); });
    thrown += Throws([&] { factory.SetUserConsent(split::UserConsent::kDeclined); });
    thrown += Throws([&] { factory.user_consent(); });
    thrown += Throws([&] { factory.Destroy(); });
    thrown += Throws([&] { factory.client().GetTreatment("user-1", "f1"); });
    CHECK_EQ(thrown, 0);
}

SPLIT_TEST(host_throwing_callbacks_do_not_escape_or_stop_the_sdk) {
    auto config = MakeLocalhostConfig();
    std::atomic<int> listener_calls{0};
    config.set_impression_listener([&](const split::ImpressionData&) {
        ++listener_calls;
        throw std::runtime_error("listener failed");
    });
    config.set_log_level(split::LogLevel::kDebug);  // every line, as before levels existed
    config.set_logger([](split::LogLevel, const std::string&) { throw std::runtime_error("logger failed"); });
    split::server_side::SplitFactory factory("localhost", config);
    std::atomic<int> handler_calls{0};
    auto client = factory.client();
    client.On(split::SdkEvent::kSdkReady, [&](auto, auto) {
        ++handler_calls;
        throw 42;
    });
    CHECK(!Throws([&] { split_test::AwaitReady(factory, 5s); }));
    for (int i = 0; i < 50; ++i) CHECK_EQ(client.GetTreatment("user-" + std::to_string(i), "f1"), "on");
    CHECK(!Throws([&] { client.GetTreatment("user-1", "missing-flag"); }));
    for (int i = 0; i < 200 && (listener_calls.load() < 50 || handler_calls.load() < 1); ++i) {
        std::this_thread::sleep_for(10ms);
    }
    CHECK(listener_calls.load() >= 50);
    CHECK_EQ(handler_calls.load(), 1);
    const auto start = std::chrono::steady_clock::now();
    CHECK(!Throws([&] { factory.Destroy(); }));
    CHECK(std::chrono::steady_clock::now() - start < 5s);
}

SPLIT_TEST(host_destroy_while_other_threads_evaluate) {
    auto factory = ReadyLocalhost(MakeLocalhostConfig());
    auto client = factory.client();
    std::atomic<bool> stop{false};
    std::atomic<int> thrown{0};
    std::vector<std::thread> workers;
    for (int t = 0; t < 8; ++t) {
        workers.emplace_back([&, t] {
            int i = 0;
            while (!stop.load()) {
                const std::string key = "user-" + std::to_string(t) + "-" + std::to_string(i++);
                try {
                    client.GetTreatment(key, "f1");
                    client.GetTreatments(key, {"f1", "f2"});
                    client.Track(key, "user", "event", 1.0);
                    (void)factory.status();
                } catch (...) {
                    ++thrown;
                }
            }
        });
    }
    std::this_thread::sleep_for(150ms);
    const auto start = std::chrono::steady_clock::now();
    factory.Destroy();
    CHECK(std::chrono::steady_clock::now() - start < 5s);
    std::this_thread::sleep_for(50ms);
    stop = true;
    for (auto& worker : workers) worker.join();
    CHECK_EQ(thrown.load(), 0);
    CHECK_EQ(client.GetTreatment("user-1", "f1"), "control");
}

SPLIT_TEST(host_destroy_from_many_threads_at_once_is_safe) {
    auto factory = ReadyLocalhost(MakeLocalhostConfig());
    std::atomic<int> thrown{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([&] {
            try {
                factory.Destroy();
            } catch (...) {
                ++thrown;
            }
        });
    }
    for (auto& thread : threads) thread.join();
    CHECK_EQ(thrown.load(), 0);
    CHECK(factory.IsDestroyed());
}

// The client-side SDK is the one that runs on the device, so it gets the same protection checks.

SPLIT_TEST(host_client_hostile_input_never_throws) {
    DeviceService service;
    auto factory = ReadyFactory(service);
    auto client = factory.client();
    const auto attributes = HostileAttributes();
    split::EvaluationOptions options;
    options.properties = split::Properties{{"", std::string("x")}, {"nan", std::nan("")}};
    int thrown = 0;
    for (const auto& text : HostileStrings()) {
        const split::Attributes* const attribute_choices[] = {nullptr, &attributes};
        for (const split::Attributes* attrs : attribute_choices) {
            const split::EvaluationOptions* const option_choices[] = {nullptr, &options};
            for (const split::EvaluationOptions* opts : option_choices) {
                thrown += Throws([&] { client.GetTreatment(text, Ref(attrs), Ref(opts)); });
                thrown += Throws([&] { client.GetTreatmentWithConfig(text, Ref(attrs), Ref(opts)); });
                thrown += Throws([&] { split::detail::DetailsAccess::Get(client, text, attrs, opts); });
                thrown += Throws([&] { client.GetTreatments({text, "f1", "f1"}, Ref(attrs), Ref(opts)); });
                thrown += Throws([&] { client.GetTreatmentsWithConfig({text}, Ref(attrs), Ref(opts)); });
                thrown += Throws([&] { client.GetTreatmentsByFlagSet(text, Ref(attrs), Ref(opts)); });
                thrown += Throws([&] { client.GetTreatmentsByFlagSets({text, "s1"}, Ref(attrs), Ref(opts)); });
                thrown += Throws([&] { client.GetTreatmentsWithConfigByFlagSet(text, Ref(attrs), Ref(opts)); });
                thrown += Throws([&] { client.GetTreatmentsWithConfigByFlagSets({text}, Ref(attrs), Ref(opts)); });
            }
        }
        thrown += Throws([&] { client.Track(text, text, 1.0); });
        thrown += Throws([&] { client.Track("user", "checkout", std::nan("")); });
        thrown += Throws([&] { client.Track("user", text, std::nullopt); });
        thrown += Throws([&] { factory.client(split::Key(text)); });
    }
    CHECK_EQ(thrown, 0);
    // The SDK still evaluates correctly afterwards.
    CHECK_EQ(client.GetTreatment("f1"), "on");
    client.Destroy();
    factory.Destroy();
}

SPLIT_TEST(host_client_every_method_is_safe_after_destroy) {
    DeviceService service;
    auto factory = ReadyFactory(service);
    auto client = factory.client();
    auto manager = factory.manager();
    factory.Destroy();
    int thrown = 0;
    thrown += Throws([&] { client.GetTreatment("f1"); });
    thrown += Throws([&] { client.GetTreatmentWithConfig("f1"); });
    thrown += Throws([&] { split::detail::DetailsAccess::Get(client, "f1"); });
    thrown += Throws([&] { client.GetTreatments({"f1"}); });
    thrown += Throws([&] { client.GetTreatmentsWithConfig({"f1"}); });
    thrown += Throws([&] { client.GetTreatmentsByFlagSet("s1"); });
    thrown += Throws([&] { client.GetTreatmentsByFlagSets({"s1"}); });
    thrown += Throws([&] { client.GetTreatmentsWithConfigByFlagSet("s1"); });
    thrown += Throws([&] { client.GetTreatmentsWithConfigByFlagSets({"s1"}); });
    thrown += Throws([&] { client.Track("user", "e"); });
    thrown += Throws([&] { client.Flush(100ms); });
    thrown += Throws([&] { client.On(split::SdkEvent::kSdkUpdate, [](auto, auto) {}); });
    thrown += Throws([&] { client.IsReady(); });
    thrown += Throws([&] { split_test::Ready(client, 10ms); });
    thrown += Throws([&] { client.key(); });
    thrown += Throws([&] { client.Destroy(); });
    thrown += Throws([&] { factory.SetUserConsent(split::UserConsent::kDeclined); });
    thrown += Throws([&] { factory.user_consent(); });
    thrown += Throws([&] { factory.IsReady(); });
    thrown += Throws([&] { factory.status(); });
    thrown += Throws([&] { factory.client("other"); });
    thrown += Throws([&] { manager.Names(); });
    thrown += Throws([&] { manager.Splits(); });
    thrown += Throws([&] { manager.Split("f1"); });
    thrown += Throws([&] { factory.Destroy(); });
    CHECK_EQ(thrown, 0);
    CHECK_EQ(client.GetTreatment("f1"), "control");
}

SPLIT_TEST(host_client_throwing_callbacks_do_not_escape_or_stop_the_sdk) {
    DeviceService service;
    auto config = service.Config();
    std::atomic<int> listener_calls{0};
    config.set_impression_listener([&](const split::ImpressionData&) {
        ++listener_calls;
        throw std::runtime_error("listener failed");
    });
    config.set_log_level(split::LogLevel::kDebug);  // every line, as before levels existed
    config.set_logger([](split::LogLevel, const std::string&) { throw std::runtime_error("logger failed"); });
    split::client_side::SplitFactory factory("device-sdk-key", split::Key("dev-1"), config);
    auto client = factory.client();
    std::atomic<int> handler_calls{0};
    client.On(split::SdkEvent::kSdkReady, [&](auto, auto) {
        ++handler_calls;
        throw 42;
    });
    CHECK(!Throws([&] { split_test::AwaitReady(factory, 10s); }));
    for (int i = 0; i < 50; ++i) {
        const split::Attributes a{{"n", std::int64_t(i)}};
        CHECK_EQ(client.GetTreatment("f1", a), "on");
    }
    for (int i = 0; i < 200 && (listener_calls.load() < 50 || handler_calls.load() < 1); ++i) {
        std::this_thread::sleep_for(10ms);
    }
    CHECK(listener_calls.load() >= 1);
    CHECK_EQ(handler_calls.load(), 1);
    const auto start = std::chrono::steady_clock::now();
    CHECK(!Throws([&] { factory.Destroy(); }));
    CHECK(std::chrono::steady_clock::now() - start < 5s);
}

SPLIT_TEST(host_client_destroy_while_other_threads_evaluate) {
    DeviceService service;
    auto factory = ReadyFactory(service);
    auto client = factory.client();
    std::atomic<bool> stop{false};
    std::atomic<int> thrown{0};
    std::vector<std::thread> workers;
    for (int t = 0; t < 8; ++t) {
        workers.emplace_back([&, t] {
            int i = 0;
            while (!stop.load()) {
                try {
                    const split::Attributes a{{"n", std::int64_t(i++)}};
                    client.GetTreatment("f1", a);
                    client.GetTreatments({"f1", "f2"});
                    client.Track("user", "event", 1.0);
                    (void)factory.status();
                    if (t == 0) client.Flush(50ms);
                } catch (...) {
                    ++thrown;
                }
            }
        });
    }
    std::this_thread::sleep_for(150ms);
    const auto start = std::chrono::steady_clock::now();
    factory.Destroy();
    CHECK(std::chrono::steady_clock::now() - start < 5s);
    std::this_thread::sleep_for(50ms);
    stop = true;
    for (auto& worker : workers) worker.join();
    CHECK_EQ(thrown.load(), 0);
    CHECK_EQ(client.GetTreatment("f1"), "control");
}

SPLIT_TEST(host_client_with_an_unreachable_service_never_blocks_the_caller) {
    // Nothing listens on port 1, so every request is refused at once.
    split::client_side::Config config;
    config.set_split_proxy("http://127.0.0.1:1");
    config.set_streaming_enabled(false);
    config.set_logger([](split::LogLevel, const std::string&) {});
    split::client_side::SplitFactory factory("device-sdk-key", split::Key("dev-1"), config);
    auto client = factory.client();
    const auto start = std::chrono::steady_clock::now();
    CHECK_EQ(client.GetTreatment("f1"), "control");
    CHECK(!client.IsReady());
    CHECK(!Throws([&] { client.Track("user", "checkout", 1.0); }));  // queued or refused, never thrown
    // The call that waits reports a timeout by returning false (the factory's variant throws).
    CHECK(!split_test::Ready(client, 300ms));
    CHECK(!split_test::Ready(factory, 300ms));  // no blocking wait on the client side: a timeout is Ready() == false
    CHECK(!Throws([&] { factory.Destroy(); }));
    CHECK(std::chrono::steady_clock::now() - start < 10s);
    CHECK_EQ(client.GetTreatment("f1"), "control");
}
