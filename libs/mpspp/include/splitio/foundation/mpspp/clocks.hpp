#ifndef __MPSPP_TIME_HPP
#define __MPSPP_TIME_HPP

#include <chrono>

namespace splitio {
namespace foundation {
namespace mpspp {
namespace detail {

constexpr const std::chrono::seconds MinJumpTime{1};

//using GenericDuration = std::chrono::duration<long, struct std::ratio<1, 1000000000>>;
using GenericDuration = std::chrono::nanoseconds;

class Clocks
{
    public:
    Clocks();
    ~Clocks() = default;
    Clocks(const Clocks&) = delete;
    Clocks(Clocks&&) = default;
    Clocks& operator=(const Clocks&) = delete;
    Clocks& operator=(Clocks&&) = default;

    void refresh();
    std::chrono::system_clock::time_point realtime_now() const;
    std::chrono::steady_clock::time_point steady_now() const;

    private:
    std::chrono::system_clock::time_point system_clock_now_;
    std::chrono::steady_clock::time_point steady_clock_now_;
    std::chrono::steady_clock::time_point last_system_now_refresh_;
    GenericDuration system_steady_diff_;
};

} // namespace detail
} // namespace mpspp
} // namespace foundation
} // namespace splitio

#endif
