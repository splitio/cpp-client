#ifndef SPLIT_TESTS_CHECK_HPP_
#define SPLIT_TESTS_CHECK_HPP_

#include <chrono>
#include <exception>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

namespace split_test {

struct Case {
    const char* name;
    void (*fn)();
};

std::vector<Case>& Registry();
void RecordFailure(const char* file, int line, const std::string& message);

// An external fixture named by the environment variable `env`: its value, or nullptr when it is
// unset or empty. Records that the running case consulted it.
const char* Fixture(const char* env);
// Marks the running case skipped because `env` is missing. When `env` is listed in
// SPLIT_TEST_REQUIRE_FIXTURES (comma-separated variable names) this is a failure instead.
void RecordSkip(const char* env, const char* file, int line);
// Marks the running case skipped for `reason` (an environment the case cannot run in).
void RecordSkipReason(const char* reason);

struct Register {
    Register(const char* name, void (*fn)()) { Registry().push_back({name, fn}); }
};

template <typename A, typename B>
void CheckEq(const A& a, const B& b, const char* expr, const char* file, int line) {
    if (!(a == b)) {
        std::ostringstream out;
        out << expr << ": got " << a << ", want " << b;
        RecordFailure(file, line, out.str());
    }
}

namespace detail_ready {
template <typename T, typename = void>
struct HasBlockUntilReady : std::false_type {};
template <typename T>
struct HasBlockUntilReady<T,
                          std::void_t<decltype(std::declval<const T&>().BlockUntilReady(std::chrono::milliseconds(0)))>>
    : std::true_type {};
}  // namespace detail_ready

// True when `target` (a factory or a client) became ready within `timeout`. A server-side factory has a
// blocking BlockUntilReady (it throws on a timeout and for a factory that could not be created). The
// client-side SDK has none, as in Dart and JavaScript, so a client-side factory or client is polled through
// IsReady(); a timeout here does not fire kSdkReadyTimedOut (Config::ready_timeout does).
template <typename Target>
bool Ready(const Target& target, std::chrono::milliseconds timeout) {
    if constexpr (detail_ready::HasBlockUntilReady<Target>::value) {
        try {
            target.BlockUntilReady(timeout);
            return true;
        } catch (const std::exception&) {
            return false;
        }
    } else {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (!target.IsReady()) {
            if (std::chrono::steady_clock::now() >= deadline) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return true;
    }
}

// Waits like Ready() and throws std::runtime_error when `target` did not become ready in time.
template <typename Target>
void AwaitReady(const Target& target, std::chrono::milliseconds timeout) {
    if (!Ready(target, timeout)) throw std::runtime_error("not ready within the timeout");
}

}  // namespace split_test

#define SPLIT_TEST(name)                                                    \
    static void name();                                                     \
    static const ::split_test::Register split_register_##name(#name, name); \
    static void name()

#define CHECK(cond)                                                 \
    do {                                                            \
        if (!(cond)) {                                              \
            ::split_test::RecordFailure(__FILE__, __LINE__, #cond); \
        }                                                           \
    } while (0)

#define CHECK_EQ(a, b) ::split_test::CheckEq((a), (b), #a " == " #b, __FILE__, __LINE__)

// Ends the running case as skipped: the fixture variable `env` is not set.
#define SKIP_FIXTURE(env)                                    \
    do {                                                     \
        ::split_test::RecordSkip((env), __FILE__, __LINE__); \
        return;                                              \
    } while (0)

// Ends the running case as skipped, with a reason printed in the report.
#define SKIP_TEST(reason)                       \
    do {                                        \
        ::split_test::RecordSkipReason(reason); \
        return;                                 \
    } while (0)

#endif
