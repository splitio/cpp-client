#ifndef SPLIT_RUNTIME_LOG_THROTTLE_HPP_
#define SPLIT_RUNTIME_LOG_THROTTLE_HPP_

#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>

namespace split::runtime {

// Keeps a warning that a caller can trigger on every call (an evaluation before the SDK is ready) from flooding the
// log: the first one is written, then at most one per `window`, and that one says how many were left out.
class LogThrottle {
public:
    explicit LogThrottle(std::chrono::milliseconds window) : window_(window) {}

    // Empty when this occurrence is to be left out. Otherwise the suffix to append to the line: "" for the first
    // occurrence of a window, or " (12 similar warnings suppressed in the last 10 s)".
    std::optional<std::string> Next() {
        const auto now = std::chrono::steady_clock::now();
        std::lock_guard<std::mutex> lock(mutex_);
        if (logged_ && now - *logged_ < window_) {
            ++suppressed_;
            return std::nullopt;
        }
        std::string suffix;
        if (suppressed_ > 0) {
            const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(now - *logged_).count();
            suffix = " (" + std::to_string(suppressed_) + " similar warnings suppressed in the last " +
                     std::to_string(seconds) + " s)";
        }
        logged_ = now;
        suppressed_ = 0;
        return suffix;
    }

private:
    const std::chrono::milliseconds window_;
    std::mutex mutex_;
    std::optional<std::chrono::steady_clock::time_point> logged_;
    std::uint64_t suppressed_ = 0;
};

}  // namespace split::runtime

#endif
