#include <chrono>
#include <splitio/components/synchronizer/readiness.hpp>

namespace splitio {
namespace components {
namespace synchronizer {

void Readiness::set()
{
    {
        std::lock_guard<std::mutex> lk{mtx_};
        ready_ = true;
    }
    cond_.notify_all();
}

bool Readiness::is_ready() const
{
    std::lock_guard<std::mutex> lk{mtx_};
    return ready_;
}

void Readiness::wait(duration_t how_long = std::chrono::steady_clock::duration::min())
{
    std::unique_lock<std::mutex> lk{mtx_};
    if (!ready_) {
        if (how_long != std::chrono::steady_clock::duration::min()) {
            cond_.wait_for(lk,how_long, [this]() { return ready_; });
        } else {
            cond_.wait(lk, [this]() { return ready_; });
        }
    }
}

} // namespace synchronizer
} // namespace components
} // namespace splitio
