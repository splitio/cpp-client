#ifndef SPLIT_TESTS_WATCHDOG_HPP_
#define SPLIT_TESTS_WATCHDOG_HPP_

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <future>
#include <thread>
#include <utility>

namespace split_test {

// Runs `body` on its own thread and waits for it. A body that does not finish within `limit` is a
// deadlock: the process exits at once with a message, because a deadlocked thread can neither be
// joined nor cancelled and hanging the whole run would hide which test it was.
inline void RunWithWatchdog(const char* what, std::chrono::milliseconds limit, std::function<void()> body) {
    std::promise<void> done;
    auto finished = done.get_future();
    std::thread worker([&done, body = std::move(body)] {
        body();
        done.set_value();
    });
    if (finished.wait_for(limit) != std::future_status::ready) {
        std::fprintf(stderr, "DEADLOCK: %s did not finish within %lld ms\n", what,
                     static_cast<long long>(limit.count()));
        std::fflush(stderr);
        std::_Exit(1);
    }
    worker.join();
}

}  // namespace split_test

#endif
