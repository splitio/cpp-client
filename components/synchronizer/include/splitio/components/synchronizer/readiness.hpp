#ifndef SPLITIO_COMPONENTS_READINESS_HPP
#define SPLITIO_COMPONENTS_READINESS_HPP

#include <condition_variable>
#include <memory>
#include <chrono>

#include <splitio/foundation/logging/logging.hpp>

namespace splitio {
namespace components {
namespace synchronizer {

class Readiness
{
    public:

    using duration_t = std::chrono::steady_clock::duration;

    Readiness() = default;
    ~Readiness() = default;
    Readiness(const Readiness&) = delete;
    Readiness(Readiness&&) noexcept = delete;
    Readiness& operator=(const Readiness&) = delete;
    Readiness& operator=(Readiness&&) = delete;

    void set();

    bool is_ready() const;

    void wait(duration_t how_long);

    private:
    bool ready_{false};
    mutable std::mutex mtx_;
    std::condition_variable cond_;
};

} // namespace synchronizer
} // namespace components
} // namespace splitio

#endif
