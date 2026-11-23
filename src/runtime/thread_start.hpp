#ifndef SPLIT_RUNTIME_THREAD_START_HPP_
#define SPLIT_RUNTIME_THREAD_START_HPP_

#include <atomic>
#include <system_error>
#include <thread>
#include <utility>

namespace split::runtime {

// Test seam: while this is positive, each StartThread call uses one up and throws std::system_error,
// as the operating system does when it cannot create a thread. It is zero in production.
inline std::atomic<int>& ThreadStartFailures() {
    static std::atomic<int> failures{0};
    return failures;
}

// Starts a thread. Throws std::system_error when it cannot start; the caller decides the fallback.
template <typename F>
std::thread StartThread(F&& body) {
    int left = ThreadStartFailures().load();
    while (left > 0 && !ThreadStartFailures().compare_exchange_weak(left, left - 1)) {
    }
    if (left > 0) throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
    return std::thread(std::forward<F>(body));
}

}  // namespace split::runtime

#endif  // SPLIT_RUNTIME_THREAD_START_HPP_
