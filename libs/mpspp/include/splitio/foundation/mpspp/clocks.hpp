#ifndef __MPSPP_TIME_HPP
#define __MPSPP_TIME_HPP

#include <chrono>
#include <utility>

namespace splitio {
namespace foundation {
namespace mpspp {
namespace detail {

constexpr const std::chrono::seconds MinJumpTime{1};

//using GenericDuration = std::chrono::duration<long, struct std::ratio<1, 1000000000>>;
using GenericDuration = std::chrono::nanoseconds;

class LoopClocks
{
    public:
    using duration_t = std::chrono::steady_clock::duration;
    using time_point_t = std::chrono::steady_clock::time_point;

    LoopClocks(duration_t max_block_time, duration_t min_wait_time);
    ~LoopClocks() = default;
    LoopClocks(const LoopClocks&) = delete;
    LoopClocks(LoopClocks&&) = default;
    LoopClocks& operator=(const LoopClocks&) = delete;
    LoopClocks& operator=(LoopClocks&&) = delete;

    void refresh();
    std::chrono::system_clock::time_point realtime_now() const;
    std::chrono::steady_clock::time_point steady_now() const;
    detail::GenericDuration calculate_times(time_point_t next_expiration) const;

    private:
    std::chrono::system_clock::time_point system_clock_now_;
    std::chrono::steady_clock::time_point steady_clock_now_;
    std::chrono::steady_clock::time_point last_system_now_refresh_;
    GenericDuration system_steady_diff_;
    const LoopClocks::duration_t max_block_time_;
    const LoopClocks::duration_t min_wait_time_;
};

} // namespace detail
} // namespace mpspp
} // namespace foundation
} // namespace splitio

#endif
