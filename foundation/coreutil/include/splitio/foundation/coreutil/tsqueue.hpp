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
/// \brief Functor class that when evaluated always returns false.
///
/// It's used as a way to handle the lack of an external awakening condition in the queue.
class AlwaysFalse
{
    public:
    bool operator()() const { return false; }
};
} // namespace detail

/// \brief Queue that allows blocking on push & pop methods and (tries to) handles concurrency approriately
/// 
/// If a pop is called on an empty queue the popping thread is blocked.
/// if a push is caled on a full queue, the popping thread is blocked.
/// If the queue is destroyed, any sleeping thread will be awaken and return from the call without an element.
///
/// \tparam T   Type of the element stored in the queue.
template <typename T>
class ThreadSafeQueue
{
    public:
    using ExtraValidation = std::function<bool(void)>;

    /// \brief Default constructor whith no external awakening condition.
    ThreadSafeQueue() : extra_{detail::AlwaysFalse{}} {}

    /// \brief Constructor that accepts an external awakening condition
    ///
    /// \param extra Function to call when a thread blocked in pop() or push is awakened.
    ///
    ///  If the function returns true, it's assumed that it was awakened by an external trigger
    ///  and such result will be reflected in the return value of the original call
    explicit ThreadSafeQueue(ExtraValidation extra) : extra_{std::move(extra)} {}

    /// \name Special functions (all deleted but destructor)
    /// \{
    ThreadSafeQueue(const ThreadSafeQueue&) = delete;
    ThreadSafeQueue& operator=(const ThreadSafeQueue&) = delete;
    ThreadSafeQueue(ThreadSafeQueue&&) = delete;
    ThreadSafeQueue& operator=(ThreadSafeQueue&&) = delete;
    /// \}

    /// \brief Class destructor.
    ///
    /// It will set the approapriate value on a shared flag, and awaken any thread blocked
    /// on push() or pop() calls.
    ~ThreadSafeQueue()
    {
        // According to https://en.cppreference.com/w/cpp/named_req/Mutex :
        // aquiring a lock here is safe since:
        // - We do have priviliges to aquire a lock (Otherwise the program would be exploding everywhere)
        // - The mutex is private to this class and only used in restricted scopes in a leak-safe fashion.
        // - No deadlock should happen unless we have a bug :)
        {
            std::unique_lock<std::mutex> lock{mutex_};
            destroyed_->store(true);
        }
        cv_.notify_all();
    }

    /// \brief Try to feth an elemen if the queue is not empty
    ///
    /// \return an element or an error signaling that the queue was empty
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

    /// \brief  Fetch an element in a blocking manner.
    ///
    /// The thraed executing this operation will block here until either:
    /// - there's an element to return
    /// - the queue's destroyed
    /// - an external signal is triggered (and the condition passed is met)
    ///
    /// \return Element or error indicating why no element is returned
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

    /// \brief Pushes an element and signals one of the threads blocked on a pop() call
    ///
    /// TODO(mredolatti): Should pass by value here and std::move into the push_back
    ///
    /// \param item Item to add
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

    /// \brief Check if the queue has items
    ///
    /// \return true if the queue's not empty
    bool has_items() const
    {
        std::unique_lock<std::mutex> lock{mutex_};
        return !queue_.empty();
    }

    /// \brief Execute any code that may alter the return value of the passed External function.
    ///
    /// As mentioned, this function is used to externally unblock threads blocked on the pop() method 
    /// of this class.
    /// Since that function's return value triggers a condition-variable signaling, any change made to it,
    /// must be made with the CV's lock aquired, so that no update is lost.
    ///
    /// \param op Code to execute that may alter the result of the extra function supplied.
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

    /// \brief CV's readt function
    ///
    /// This private function is passed to the CV, in order to check whether the awakening is spurious or real.
    ///
    /// \param destroyed atomic bool that tells us if the class has been destroyed and no member should be accessed.
    ///
    /// \return true if there's a reason to unblock the thread.
    bool ready(const std::shared_ptr<std::atomic_bool>& destroyed)
    {
        return destroyed->load() || extra_() || !queue_.empty();
    }
};

} // namespace coreutil
} // namespace foundation
} // namespace splitio

#endif
