#ifndef __MPSPP_TYPES_HPP
#define __MPSPP_TYPES_HPP

#include <chrono>

namespace splitio {
namespace foundation {
namespace mpspp {
namespace types {

using SystemTimePoint = std::chrono::system_clock::time_point;
using RealTimePoint = std::chrono::steady_clock::time_point;


} // namespace types
} // namespace mpspp
} // namespace foundation
} // namespace splitio

#endif
