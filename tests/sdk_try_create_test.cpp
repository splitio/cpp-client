// TryCreate turns every way a constructor can fail into an SdkError value, and never lets anything escape.
#include <cstdlib>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>

#include "check.hpp"
#include "sdk/try_create.hpp"

using split::SdkError;
using split::detail::TryCreate;

// A switch that makes every allocation on this thread fail while it is on, to run TryCreate's handlers as they
// run when memory is gone. The replacement forwards to malloc when the switch is off, so the other cases are not
// affected.
namespace {
thread_local bool g_fail_allocations = false;
}  // namespace

void* operator new(std::size_t size) {
    if (g_fail_allocations) throw std::bad_alloc();
    if (void* p = std::malloc(size == 0 ? 1 : size)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace {

// Runs TryCreate on `make`, which switches allocation failure on before it throws. Returns nullopt when
// something escaped. The switch is off again before the caller looks at the result.
template <typename Make>
std::optional<split::CreateResult<int>> RunWithoutMemory(Make make) {
    std::optional<split::CreateResult<int>> result;
    try {
        result.emplace(TryCreate<int>(make));
    } catch (...) {
        result.reset();
    }
    g_fail_allocations = false;
    return result;
}

}  // namespace

SPLIT_TEST(try_create_returns_the_value_on_success) {
    auto result = TryCreate<int>([] { return 42; });
    CHECK(result.ok());
    CHECK(static_cast<bool>(result));
    CHECK_EQ(*result.value, 42);
    CHECK(!result.error);
}

SPLIT_TEST(try_create_passes_an_sdk_error_on_unchanged) {
    auto result = TryCreate<int>([]() -> int { throw SdkError(SdkError::Kind::kInvalidSdkKey, "bad key"); });
    CHECK(!result.ok());
    CHECK(!result.value);
    CHECK(result.error && result.error->kind() == SdkError::Kind::kInvalidSdkKey);
    CHECK_EQ(std::string(result.error->what()), std::string("bad key"));
}

SPLIT_TEST(try_create_reports_out_of_memory_without_allocating_a_message) {
    auto result = TryCreate<int>([]() -> int { throw std::bad_alloc(); });
    CHECK(!result.ok());
    CHECK(result.error && result.error->kind() == SdkError::Kind::kStart);
    CHECK_EQ(std::string(result.error->what()), std::string("out of memory"));
}

SPLIT_TEST(try_create_names_any_other_exception_in_a_start_error) {
    auto result = TryCreate<int>([]() -> int { throw std::runtime_error("disk gone"); });
    CHECK(!result.ok());
    CHECK(result.error && result.error->kind() == SdkError::Kind::kStart);
    CHECK_EQ(std::string(result.error->what()), std::string("could not start the SDK: disk gone"));
}

SPLIT_TEST(try_create_catches_what_is_not_even_an_exception) {
    auto result = TryCreate<int>([]() -> int { throw 7; });
    CHECK(!result.ok());
    CHECK(result.error && result.error->kind() == SdkError::Kind::kStart);
    CHECK_EQ(std::string(result.error->what()), std::string("could not start the SDK: unknown error"));
}

// SdkError copies its message into heap storage (it is a std::runtime_error), so building one inside a
// handler can itself throw when memory is gone. The handlers must not allocate.
SPLIT_TEST(try_create_handlers_do_not_allocate_when_memory_is_gone) {
    const std::runtime_error disk_gone("disk gone");
    const auto from_bad_alloc = RunWithoutMemory([]() -> int {
        g_fail_allocations = true;
        throw std::bad_alloc();
    });
    CHECK(from_bad_alloc.has_value());
    CHECK(from_bad_alloc && from_bad_alloc->error && from_bad_alloc->error->kind() == SdkError::Kind::kStart);
    CHECK(from_bad_alloc && from_bad_alloc->error && std::string(from_bad_alloc->error->what()) == "out of memory");

    // A message that needs memory to build falls back to the out-of-memory error.
    const auto from_std_exception = RunWithoutMemory([disk_gone]() -> int {
        g_fail_allocations = true;
        throw disk_gone;
    });
    CHECK(from_std_exception.has_value());
    CHECK(from_std_exception && from_std_exception->error &&
          from_std_exception->error->kind() == SdkError::Kind::kStart);
    CHECK(from_std_exception && from_std_exception->error &&
          std::string(from_std_exception->error->what()) == "out of memory");

    const auto from_unknown = RunWithoutMemory([]() -> int {
        g_fail_allocations = true;
        throw 7;
    });
    CHECK(from_unknown.has_value());
    CHECK(from_unknown && from_unknown->error && from_unknown->error->kind() == SdkError::Kind::kStart);
    CHECK(from_unknown && from_unknown->error &&
          std::string(from_unknown->error->what()) == "could not start the SDK: unknown error");
}
