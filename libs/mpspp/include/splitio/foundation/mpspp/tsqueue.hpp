#ifndef __MPSPP_UTIL_QUEUE
#define __MPSPP_UTIL_QUEUE

#include <deque>
#include <mutex>

namespace splitio {
namespace foundation {
namespace mpspp {
namespace util {

template <typename T>
class ThreadSafeQueue
{
    public:
    ThreadSafeQueue() = default;
    T pop()
    {
        std::lock_guard<std::mutex> lock{mutex_};
        auto item = std::move(queue_.front());
        queue_.pop_front();
        return item;
    }

    void push(T&& item)
    {
        std::lock_guard<std::mutex> lock{mutex_};
        queue_.push_back(std::move(item));
    }

    void push(const T& item)
    {
        std::lock_guard<std::mutex> lock{mutex_};
        queue_.push_back(item);
    }

    bool has_items() const
    {
        std::lock_guard<std::mutex> lock{mutex_};
        return !queue_.empty();
    }

    private:
    mutable std::mutex mutex_;
    std::deque<T> queue_;
};

} // namespace util
} // namespace mpspp
} // namespace foundation
} // namespace splitio

#endif
