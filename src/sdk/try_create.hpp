#ifndef SPLIT_SDK_TRY_CREATE_HPP_
#define SPLIT_SDK_TRY_CREATE_HPP_

#include <exception>
#include <new>
#include <optional>
#include <string>

#include "split/types.hpp"

namespace split::detail {

// Runs `make`, which builds a `T` and may throw, and returns the result or the error instead of
// throwing. This is the one place that turns the constructors' exceptions into values, so every
// `TryCreate` behaves like its constructor.
//
// Nothing escapes: an `SdkError` is passed on as it is, and any other exception becomes
// `SdkError::Kind::kStart`.
template <typename T, typename Make>
CreateResult<T> TryCreate(Make&& make) {
    try {
        return CreateResult<T>{std::optional<T>(make()), std::nullopt};
    } catch (const SdkError& e) {
        return CreateResult<T>{std::nullopt, e};
    } catch (const std::bad_alloc&) {
        // A short literal, so that building the message does not need memory that is not there.
        return CreateResult<T>{std::nullopt, SdkError(SdkError::Kind::kStart, "out of memory")};
    } catch (const std::exception& e) {
        return CreateResult<T>{std::nullopt,
                               SdkError(SdkError::Kind::kStart, std::string("could not start the SDK: ") + e.what())};
    } catch (...) {
        return CreateResult<T>{std::nullopt,
                               SdkError(SdkError::Kind::kStart, "could not start the SDK: unknown error")};
    }
}

}  // namespace split::detail

#endif
