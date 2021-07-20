#ifndef SPLITIO_FOUNDATION_COREUTIL_AWAITER_HPP
#define SPLITIO_FOUNDATION_COREUTIL_AWAITER_HPP

#include <mutex>
#include <condition_variable>

namespace splitio {
namespace foundation {
namespace coreutil {

class Awaiter
{
    public:

    explicit Awaiter(bool initial_state)
        : ready_{initial_state}
    {}

    Awaiter() = delete;
    ~Awaiter() = default;

    void set()
    {
        {
            std::lock_guard<std::mutex> lk{mtx_};
            ready_ = true;
        }
        var_.notify_all();
    }

    void wait()
    {
        std::unique_lock<std::mutex> lock{mtx_};
        if (!ready_) {
            var_.wait(lock, [this] { return ready_; });
        }
    }

    bool is_ready() const
    {
        std::lock_guard<std::mutex> lk{mtx_};
        return ready_;
    }

    void reset()
    {
        std::lock_guard<std::mutex> lk{mtx_};
        ready_ = false;
    }

    private:
    bool ready_;
    mutable std::mutex mtx_;
    std::condition_variable var_;
};

} // namespace coreutil
} // namespace foundation
} // namespace splitio

#endif
