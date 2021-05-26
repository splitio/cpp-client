#ifndef SPLITIO_FOUNDATION_COREUTIL_THREADSAFE_QUEUE_HPP
#define SPLITIO_FOUNDATION_COREUTIL_THREADSAFE_QUEUE_HPP

#include <condition_variable>
#include <functional>
#include <memory>
#include <deque>
#include <mutex>
#include <atomic>

#include <splitio/foundation/coreutil/expected.hpp>

namespace splitio {
namespace foundation {
namespace coreutil {

enum class QueueStatus {
    Empty,
    Destroyed,
    ExternalAwakening
};

namespace detail {
    class AlwaysFalse
    {
        public:
        bool operator()() const { return false; }
    };
}// namespace detail

template <typename T>
class ThreadSafeQueue
{
    public:
    using ExtraValidation = std::function<bool(void)>;

    ThreadSafeQueue() : extra_{detail::AlwaysFalse{}} {}
    explicit ThreadSafeQueue(ExtraValidation extra) : extra_{std::move(extra)} {}
    ThreadSafeQueue(const ThreadSafeQueue&) = delete;
    ThreadSafeQueue& operator=(const ThreadSafeQueue&) = delete;
    ThreadSafeQueue(ThreadSafeQueue&&) = delete;
    ThreadSafeQueue& operator=(ThreadSafeQueue&&) = delete;
    ~ThreadSafeQueue()
    {
        // According to https://en.cppreference.com/w/cpp/named_req/Mutex :
        // aquiring a lock here is safe since:
        // - We do have priviliges to aquire a lock (Otherwise the program would be exploding everywhere)
        // - The mutex is private to this class and only used in restricted scopes in a leak-safe fashion.
        // - No deadlock should happen unless we have a bug :)
        { std::unique_lock<std::mutex> lock{mutex_};
            destroyed_->store(true);
        }
        cv_.notify_all(); 
    }

    Expected<T, QueueStatus> pop_if_not_empty()
    {
        auto destroyed = destroyed_;
        std::unique_lock<std::mutex> lock{mutex_};
        if (destroyed->load()) {
            return Unexpected<QueueStatus>{QueueStatus::Destroyed};
        }
        if (queue_.empty()) {
            return Unexpected<QueueStatus>{QueueStatus::Empty};
        }
        auto item = std::move(queue_.front());
        queue_.pop_front();
        return Expected<T, QueueStatus>{std::move(item)};
    }

    Expected<T, QueueStatus> pop()
    {
        auto destroyed = destroyed_;
        std::unique_lock<std::mutex> lock{mutex_};
        if (destroyed->load()) {
            return Unexpected<QueueStatus>{QueueStatus::Destroyed};
        }

        if (queue_.empty()) {
            cv_.wait(lock, [this, destroyed] { return ready(destroyed); });
        }

        // In case we woke up after this instance was wiped
        if (destroyed->load()) {
            return Unexpected<QueueStatus>{QueueStatus::Destroyed};
        }

        if (extra_()) {
            return Unexpected<QueueStatus>{QueueStatus::ExternalAwakening};
        }

        // Ok, we have an element
        auto item = std::move(queue_.front());
        queue_.pop_front();
        return Expected<T, QueueStatus>{std::move(item)};
    }

    void push(T&& item)
    {
        auto destroyed = destroyed_;
        {
            std::unique_lock<std::mutex> lock{mutex_};
            if (destroyed->load()) {
                return;
            }
            queue_.push_back(std::forward<T>(item));
        }
        cv_.notify_one();
    }

    bool has_items() const
    {
        std::unique_lock<std::mutex> lock{mutex_};
        return !queue_.empty();
    }

    void update_external_condition(const std::function<void(void)>& op)
    {
        {
            std::unique_lock<std::mutex> lock{mutex_};
            op();
        }
        cv_.notify_all();
    }

    private:
    std::deque<T> queue_;
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    ExtraValidation extra_;

    // Every thread attempting an operation in the queue has the danger of being temporarily block (on the mutex or the cv),
    // while the queue is destroyed. It should NOT happen, but if it does, it's dangling hell.
    // To prevent that from happening we need some sort of status flag that the threads can check upon being awaken/freed from a lock
    // in order to abort the opeation if the container has been destroyed.
    // Such flag is made shared pointer in order to guarantee that every thread has a local copy
    // (which implies a +1 reference count) to the queue's destroyed status flag.
    // If it were a single bool, it would be destroyed together with the class. Making it a shared poiter stored in the heap ensures that
    // the flag will live as long as the queue is alive OR any thread is on the wait queue.
    std::shared_ptr<std::atomic_bool> destroyed_{std::make_shared<std::atomic_bool>(false)};

    bool ready(const std::shared_ptr<std::atomic_bool>& destroyed)
    {
        return destroyed->load() || extra_() || !queue_.empty();
    }
};

} // namespace coreutil
} // namespace foundation
} // namespace splitio

#endif
