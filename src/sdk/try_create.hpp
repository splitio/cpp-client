#ifndef SPLIT_SDK_TRY_CREATE_HPP_
#define SPLIT_SDK_TRY_CREATE_HPP_

#include <exception>
#include <new>
#include <optional>
#include <string>

#include "split/types.hpp"

namespace split::detail {

// The errors a failing `TryCreate` falls back on. An `SdkError` is a `std::runtime_error`, which copies its
// message into heap storage, so building one while memory is gone can itself throw. These are built once, at
// program start (see `kPreparedErrors`), and copied from there: copying a standard exception class is
// guaranteed not to throw.
struct PreparedErrors {
    SdkError out_of_memory{SdkError::Kind::kStart, "out of memory"};
    SdkError unknown{SdkError::Kind::kStart, "could not start the SDK: unknown error"};
};

inline const PreparedErrors& Prepared() {
    static const PreparedErrors errors;
    return errors;
}

// Forces the construction at program start, while there is memory to spare; a failure there ends the process
// before the SDK is used, not inside a handler.
inline const PreparedErrors& kPreparedErrors = Prepared();

template <typename T>
CreateResult<T> Failed(const SdkError& error) noexcept {
    return CreateResult<T>{std::nullopt, error};
}

// A start error that names `what`. Building the message needs memory; when there is none the prepared
// out-of-memory error is returned instead. Never throws.
template <typename T>
CreateResult<T> FailedWith(const char* what) noexcept {
    try {
        return CreateResult<T>{std::nullopt,
                               SdkError(SdkError::Kind::kStart, std::string("could not start the SDK: ") + what)};
    } catch (...) {
        return Failed<T>(Prepared().out_of_memory);
    }
}

// Runs `make`, which builds a `T` and may throw, and returns the result or the error instead of
// throwing. This is the one place that turns the constructors' exceptions into values, so every
// `TryCreate` behaves like its constructor.
//
// Nothing escapes: an `SdkError` is passed on as it is, and any other exception becomes
// `SdkError::Kind::kStart`. The handlers allocate nothing that can fail: they copy a prepared error or, where
// a message has to be built, fall back to one when that fails.
template <typename T, typename Make>
CreateResult<T> TryCreate(Make&& make) {
    try {
        return CreateResult<T>{std::optional<T>(make()), std::nullopt};
    } catch (const SdkError& e) {
        return Failed<T>(e);
    } catch (const std::bad_alloc&) {
        return Failed<T>(Prepared().out_of_memory);
    } catch (const std::exception& e) {
        return FailedWith<T>(e.what());
    } catch (...) {
        return Failed<T>(Prepared().unknown);
    }
}

}  // namespace split::detail

#endif
