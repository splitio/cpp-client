// Fork tests: an application that forks after the SDK was created (a prefork server, a daemon
// that daemonizes late). Only the forking thread survives in the child, so the SDK threads of an
// inherited factory are gone and any lock one of them held stays locked. The inherited factory must
// not hang, crash or terminate the child; it returns control and says why once. A factory created
// in the child after the fork must work. POSIX only.
#ifndef _WIN32

#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "check.hpp"
#include "core/json.hpp"
#include "mock_server.hpp"
#include "runtime/fork.hpp"
#include "split/client_side.hpp"
#include "split/server_side.hpp"

using namespace std::chrono_literals;
using split::core::Json;

namespace {

// True when the test binary is built with AddressSanitizer (GCC defines the macro; Clang has the
// feature test).
#if defined(__SANITIZE_ADDRESS__)
constexpr bool kUnderAddressSanitizer = true;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
constexpr bool kUnderAddressSanitizer = true;
#else
constexpr bool kUnderAddressSanitizer = false;
#endif
#else
constexpr bool kUnderAddressSanitizer = false;
#endif

// The same for ThreadSanitizer.
#if defined(__SANITIZE_THREAD__)
constexpr bool kUnderThreadSanitizer = true;
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer)
constexpr bool kUnderThreadSanitizer = true;
#else
constexpr bool kUnderThreadSanitizer = false;
#endif
#else
constexpr bool kUnderThreadSanitizer = false;
#endif

Json MakeFlag(const std::string& name, const std::string& treatment) {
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
        {"configurations", Json::object()},
        {"sets", Json::array()},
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

bool EndsWith(const std::string& text, const std::string& suffix) {
    return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

// Lines the SDK logged that name the fork. A lock-free counter: the child must not take a lock a
// vanished thread may have held.
std::atomic<int> fork_messages{0};

split::server_side::Config StandaloneConfig(const std::string& url) {
    split::server_side::Config config;
    config.urls = split::ServiceUrls::FromSplitProxy(url);
    config.streaming_enabled = false;
    config.logger = [](split::LogLevel, const std::string& message) {
        if (message.find("fork") != std::string::npos) ++fork_messages;
    };
    return config;
}

// The parent process: a backend, one standalone factory with handles, as an application holds them.
struct Parent {
    Parent()
        : server([](const split_test::Request& r) -> split_test::Response {
              if (EndsWith(r.path, "/splitChanges")) {
                  const bool first = r.Param("since") == "-1";
                  const Json flags = first ? Json::array({MakeFlag("f1", "on")}) : Json::array();
                  return {200, Json{{"ff", {{"d", flags}, {"s", first ? -1 : 10}, {"t", 10}}},
                                    {"rbs", {{"d", Json::array()}, {"s", -1}, {"t", -1}}}}
                                   .dump()};
              }
              return {200, ""};
          }),
          factory(std::make_unique<split::server_side::SplitFactory>("fork-test-parent-key",
                                                                     StandaloneConfig(server.Url()))) {
        factory->BlockUntilReady(5s);
        client = std::make_unique<split::server_side::SplitClient>(factory->client());
        manager = std::make_unique<split::SplitManager>(factory->manager());
    }

    split_test::MockServer server;
    std::unique_ptr<split::server_side::SplitFactory> factory;
    std::unique_ptr<split::server_side::SplitClient> client;
    std::unique_ptr<split::SplitManager> manager;
};

constexpr int kOk = 0;

// What the child does with the factory it inherited, then with a factory of its own. Returns 0, or
// the number of the first check that failed. A hang ends in SIGALRM, which the parent reports.
int ChildBody(Parent& parent) {
    fork_messages = 0;
    const auto started = std::chrono::steady_clock::now();
    auto& client = *parent.client;

    // 1-4: the inherited handles answer at once, without a thread or a lock of the parent.
    if (client.GetTreatment("user-1", "f1") != "control") return 1;
    if (split::detail::DetailsAccess::Get(client, "user-1", "f1").error != split::EvaluationError::kException) return 2;
    if (!client.GetTreatments("user-1", {"f1", "f2"}).count("f1")) return 3;
    if (client.Track("user-1", "user", "checkout", 1.0)) return 4;

    // 5-9: status, readiness, flush and the manager report an unusable factory.
    if (parent.factory->IsReady() || parent.factory->status().ready) return 5;
    if (client.Flush(200ms)) return 6;
    if (!parent.manager->Names().empty() || !parent.manager->Splits().empty()) return 7;
    if (parent.manager->Split("f1").has_value()) return 8;
    bool threw = false;
    try {
        parent.factory->BlockUntilReady(100ms);
    } catch (const split::SdkError&) {
        threw = true;
    }
    if (!threw) return 9;

    // 10: the reason is logged once, not once per call.
    if (fork_messages.load() != 1) return 10;

    // 11-12: destroy returns, and dropping the last handles does not join threads that are gone.
    parent.factory->Destroy();
    if (!parent.factory->IsDestroyed()) return 11;
    parent.client.reset();
    parent.manager.reset();
    parent.factory.reset();

    // 13-16: a factory created in the child works.
    {
        split::server_side::SplitFactory own("fork-test-child-key", StandaloneConfig(parent.server.Url()));
        own.BlockUntilReady(5s);
        auto own_client = own.client();
        if (own_client.GetTreatment("user-1", "f1") != "on") return 13;
        if (!own_client.Track("user-1", "user", "checkout", 1.0)) return 14;
        if (!own.status().ready) return 15;
        own.Destroy();
        if (!own.IsDestroyed()) return 16;
    }
    if (std::chrono::steady_clock::now() - started > 20s) return 17;
    return kOk;
}

// Forks, runs `child_body` in the child under an alarm, and returns what happened.
std::string ForkAndCheck(Parent& parent) {
    const pid_t pid = ::fork();
    if (pid < 0) return "fork failed";
    if (pid == 0) {
        ::alarm(40);
        int code = 99;
        try {
            code = ChildBody(parent);
        } catch (...) {
            code = 98;
        }
        ::_exit(code);
    }
    int status = 0;
    if (::waitpid(pid, &status, 0) != pid) return "waitpid failed";
    if (WIFSIGNALED(status)) return "child killed by signal " + std::to_string(WTERMSIG(status));
    if (WIFEXITED(status) && WEXITSTATUS(status) == kOk) return "";
    return "child check " + std::to_string(WEXITSTATUS(status)) + " failed";
}

}  // namespace

// Not run under AddressSanitizer. A child forked while another thread of the parent (the SDK's sync thread,
// say) holds one of the sanitizer runtime's own locks can spin on it forever or be killed by the test's alarm.
// Repeated runs (15 each, 12 November 2026) of this test and of
// `client_inherited_through_fork_returns_control_and_a_new_one_works` failed or hung under ASan on GCC 11.4 (one
// of them 12 times in 15) and GCC 13.3 (8 and 14 times in 15); a gdb backtrace of a hung GCC 11 child showed it
// in `__sanitizer::StaticSpinMutex::LockSlow` inside the atfork child handler. Both pass without a sanitizer.
constexpr bool kAsanForkUnsafe = kUnderAddressSanitizer;

SPLIT_TEST(fork_inherited_factory_returns_control_and_child_factory_works) {
    if (kAsanForkUnsafe) SKIP_TEST("fork under ASan can hang or kill the child (sanitizer runtime locks)");
    Parent parent;
    CHECK_EQ(parent.client->GetTreatment("user-1", "f1"), "on");
    CHECK_EQ(ForkAndCheck(parent), "");
    // The parent is not affected by the child.
    CHECK_EQ(parent.client->GetTreatment("user-1", "f1"), "on");
    CHECK(parent.factory->IsReady());
    CHECK(parent.client->Track("user-1", "user", "checkout", 1.0));
}

// Forks while other threads use the factory and create factories, so the SDK's locks are often held
// at the moment of the fork. Every child must still finish.
//
// Not run under AddressSanitizer. Its allocator is not fork-safe: when another thread of the parent
// holds the allocator's internal spin lock at the moment of the fork, the child spins on it forever
// the first time it allocates (a gdb backtrace on Linux GCC 11 showed the child's sync thread inside
// `__sanitizer::StaticSpinMutex::LockSlow`, with no SDK frame holding anything). glibc's malloc
// registers fork handlers and has no such problem, which the same test shows: 100 runs of about 80
// forks each completed on Linux GCC 11 without a sanitizer. The single-threaded test above still runs
// under every sanitizer.
//
// Not run under ThreadSanitizer either: its documentation does not support a fork of a multi-threaded
// process, and in this test the child dies inside the TSan runtime (a SEGV with no SDK frame, "nested bug
// in the same thread", exit status 66) on Linux Clang. The single-threaded test runs under TSan with
// `die_after_fork=0` (set in CMakeLists.txt) and passes.
SPLIT_TEST(fork_while_threads_use_the_sdk) {
    if (kUnderAddressSanitizer || kUnderThreadSanitizer) return;
    Parent parent;
    std::atomic<bool> stop{false};
    std::vector<std::thread> workers;
    for (int i = 0; i < 3; ++i) {
        workers.emplace_back([&, i] {
            while (!stop.load()) {
                parent.client->GetTreatment("user-" + std::to_string(i), "f1");
                parent.client->Track("user-" + std::to_string(i), "user", "event");
                parent.manager->Names();
            }
        });
    }
    workers.emplace_back([&] {
        // Factories come and go, which takes the registry lock the child needs to create its own.
        const auto dir =
            std::filesystem::temp_directory_path() /
            ("split-fork-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(dir);
        const Json flags{{"ff", {{"d", Json::array({MakeFlag("f1", "on")})}, {"s", -1}, {"t", 10}}},
                         {"rbs", {{"d", Json::array()}, {"s", -1}, {"t", -1}}}};
        std::ofstream(dir / "flags.json") << flags.dump();
        split::server_side::Config config;
        config.split_file = (dir / "flags.json").string();
        config.segment_directory = dir.string();
        config.logger = [](split::LogLevel, const std::string&) {};
        while (!stop.load()) {
            split::server_side::SplitFactory short_lived("localhost", config);
            short_lived.Destroy();
        }
        std::filesystem::remove_all(dir);
    });
    int failures = 0;
    for (int i = 0; i < 40 && failures == 0; ++i) {
        const std::string result = ForkAndCheck(parent);
        if (!result.empty()) {
            ++failures;
            CHECK_EQ(result, "");
        }
        std::this_thread::sleep_for(5ms);
    }
    stop = true;
    for (auto& worker : workers) worker.join();
    CHECK_EQ(failures, 0);
}

SPLIT_TEST(client_evaluation_target_inherited_through_fork_keeps_original_client) {
    if (kAsanForkUnsafe) SKIP_TEST("fork under ASan can hang or kill the child (sanitizer runtime locks)");
    split_test::MockServer server([](const split_test::Request& r) -> split_test::Response {
        if (EndsWith(r.path, "/splitChanges")) {
            const bool first = r.Param("since") == "-1";
            const Json flags = first ? Json::array({MakeFlag("f1", "on")}) : Json::array();
            return {200, Json{{"ff", {{"d", flags}, {"s", first ? -1 : 10}, {"t", 10}}},
                              {"rbs", {{"d", Json::array()}, {"s", -1}, {"t", -1}}}}
                             .dump()};
        }
        if (r.path.rfind("/api/memberships/", 0) == 0) {
            return {200, Json{{"ms", {{"k", Json::array()}}}, {"ls", {{"k", Json::array()}}}}.dump()};
        }
        return {200, ""};
    });
    split::client_side::Config config;
    config.urls = split::ServiceUrls::FromSplitProxy(server.Url());
    config.streaming_enabled = false;
    config.logger = [](split::LogLevel, const std::string&) {};
    auto factory = split::client_side::SplitFactory::Create("fork-test-client-key", "device-1", config);
    factory.BlockUntilReady(5s);

    const pid_t pid = ::fork();
    CHECK(pid >= 0);
    if (pid == 0) {
        const auto target = split::client_side::MakeEvaluationTarget(factory);
        const auto details = target.evaluate("device-1", "f1", {});
        ::_exit(details.error == split::EvaluationError::kException ? 0 : 2);
    }
    int status = 0;
    CHECK_EQ(::waitpid(pid, &status, 0), pid);
    CHECK(WIFEXITED(status));
    CHECK_EQ(WEXITSTATUS(status), 0);
    factory.Destroy();
}

// The generation counter is what tells an object it was inherited through a fork: it stays put
// in the process that never forked, and goes up by one in each child.
SPLIT_TEST(fork_generation_is_unchanged_in_the_parent_and_one_higher_in_each_child) {
    const std::uint64_t before = split::runtime::ForkGeneration();
    CHECK_EQ(split::runtime::ForkGeneration(), before);
    const pid_t pid = ::fork();
    CHECK(pid >= 0);
    if (pid == 0) {
        const std::uint64_t in_child = split::runtime::ForkGeneration();
        // A child that forks again is one generation further.
        const pid_t grandchild = ::fork();
        if (grandchild == 0) ::_exit(split::runtime::ForkGeneration() == in_child + 1 ? 0 : 3);
        int status = 0;
        ::waitpid(grandchild, &status, 0);
        ::_exit(in_child == before + 1 && WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : 2);
    }
    int status = 0;
    CHECK_EQ(::waitpid(pid, &status, 0), pid);
    CHECK(WIFEXITED(status));
    CHECK_EQ(WEXITSTATUS(status), 0);
    CHECK_EQ(split::runtime::ForkGeneration(), before);
}

// Abandoned objects are never destroyed, from any thread, and a null pointer is ignored.
SPLIT_TEST(fork_abandoned_objects_are_never_destroyed) {
    static std::atomic<int> destroyed{0};
    struct Probe {
        ~Probe() { ++destroyed; }
    };
    split::runtime::AbandonAfterFork(nullptr);
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([] {
            for (int i = 0; i < 50; ++i) split::runtime::AbandonAfterFork(new Probe);
        });
    }
    for (auto& thread : threads) thread.join();
    CHECK_EQ(destroyed.load(), 0);
}

#endif
