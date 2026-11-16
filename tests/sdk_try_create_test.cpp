// TryCreate turns every way a constructor can fail into an SdkError value, and never lets anything escape.
#include <algorithm>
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

// ThreadSanitizer's runtime defines every operator new and delete itself, so replacing them here is a duplicate
// definition at link time. Under it the replacements are left out and the out-of-memory case is skipped.
#if defined(__SANITIZE_THREAD__)
#define SPLIT_REPLACE_ALLOCATOR 0
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer)
#define SPLIT_REPLACE_ALLOCATOR 0
#endif
#endif
#ifndef SPLIT_REPLACE_ALLOCATOR
#define SPLIT_REPLACE_ALLOCATOR 1
#endif

#if SPLIT_REPLACE_ALLOCATOR
// Every form of allocation and deallocation is replaced together, all on malloc and free. Replacing only some
// of them leaves the others on the sanitizer's allocator, and memory from one allocator freed by the other is an
// alloc-dealloc-mismatch under AddressSanitizer (std::stable_sort allocates through the nothrow form).
namespace {

void* Allocate(std::size_t size) {
    if (g_fail_allocations) throw std::bad_alloc();
    if (void* p = std::malloc(size == 0 ? 1 : size)) return p;
    throw std::bad_alloc();
}

void* AllocateNoThrow(std::size_t size) noexcept {
    if (g_fail_allocations) return nullptr;
    return std::malloc(size == 0 ? 1 : size);
}

#if defined(__cpp_aligned_new) && !defined(_WIN32)
void* AllocateAligned(std::size_t size, std::align_val_t alignment) noexcept {
    if (g_fail_allocations) return nullptr;
    void* p = nullptr;
    const std::size_t align = std::max(static_cast<std::size_t>(alignment), sizeof(void*));
    if (posix_memalign(&p, align, size == 0 ? 1 : size) != 0) return nullptr;
    return p;
}
#endif

}  // namespace

void* operator new(std::size_t size) { return Allocate(size); }
void* operator new[](std::size_t size) { return Allocate(size); }
void* operator new(std::size_t size, const std::nothrow_t&) noexcept { return AllocateNoThrow(size); }
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept { return AllocateNoThrow(size); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { std::free(p); }
#if defined(__cpp_aligned_new) && !defined(_WIN32)
void* operator new(std::size_t size, std::align_val_t alignment) {
    if (void* p = AllocateAligned(size, alignment)) return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size, std::align_val_t alignment) {
    if (void* p = AllocateAligned(size, alignment)) return p;
    throw std::bad_alloc();
}
void* operator new(std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept {
    return AllocateAligned(size, alignment);
}
void* operator new[](std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept {
    return AllocateAligned(size, alignment);
}
void operator delete(void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }
void operator delete(void* p, std::align_val_t, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete[](void* p, std::align_val_t, const std::nothrow_t&) noexcept { std::free(p); }
#endif
#endif  // SPLIT_REPLACE_ALLOCATOR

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
#if !SPLIT_REPLACE_ALLOCATOR
    SKIP_TEST("allocation cannot be replaced under ThreadSanitizer");
#endif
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
