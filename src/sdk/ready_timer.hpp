#ifndef SPLIT_SDK_READY_TIMER_HPP_
#define SPLIT_SDK_READY_TIMER_HPP_

#include <chrono>
#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace split::detail {

// The `readyTimeout` of a factory: one thread that calls `on_expired(scope)` when the deadline of a scope
// passes, unless it was cancelled first. A scope is the events scope of a key (client-side mode) or "".
// Arming a scope that is already armed replaces its deadline.
//
// The callback runs on the timer thread with no lock held and must not call Stop. Stop wakes the thread, waits
// for a callback that is running and joins; after it returns nothing is called.
class ReadyTimer {
public:
    using Expired = std::function<void(const std::string& scope)>;

    // Throws std::system_error when the thread cannot start.
    explicit ReadyTimer(Expired on_expired);
    ~ReadyTimer();
    ReadyTimer(const ReadyTimer&) = delete;
    ReadyTimer& operator=(const ReadyTimer&) = delete;

    void Arm(const std::string& scope, std::chrono::steady_clock::time_point deadline);
    void Cancel(const std::string& scope);
    void Stop();

private:
    void Run();
    // Removes and returns the scopes whose deadline has passed; `next` is the earliest deadline left.
    std::vector<std::string> TakeDue(std::chrono::steady_clock::time_point& next);

    Expired on_expired_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::map<std::string, std::chrono::steady_clock::time_point> deadlines_;
    bool stopped_ = false;
    std::thread thread_;
};

}  // namespace split::detail

#endif
