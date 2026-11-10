// TryCreate turns every way a constructor can fail into an SdkError value, and never lets anything escape.
#include <new>
#include <stdexcept>
#include <string>

#include "check.hpp"
#include "sdk/try_create.hpp"

using split::SdkError;
using split::detail::TryCreate;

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
