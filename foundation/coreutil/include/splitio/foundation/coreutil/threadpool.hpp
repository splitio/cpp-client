#ifndef SPLITIO_FOUNDATION_COREUTIL_THREADPOOL
#define SPLITIO_FOUNDATION_COREUTIL_THREADPOOL

#include <atomic>
#include <functional>
#include <thread>
#include <list>

#include <splitio/foundation/coreutil/tsqueue.hpp>
#include <splitio/foundation/coreutil/tguard.hpp>

namespace splitio {
namespace foundation {
namespace coreutil {

namespace detail {

/// \brief Wrapper class for tasks being submitted
///
/// The main goal of this class is to wrap a non-value callback (a centinel value)
/// In order to unblock a thread that blocked in the worker queue's pop() method.
class CallableWrapper
{
    public:
    using Callable = std::function<void(void)>; 

    explicit CallableWrapper(Callable f) : w_{std::move(f)} {}
    static CallableWrapper Centinel() { return CallableWrapper{}; }
    ~CallableWrapper() = default;
    CallableWrapper(const CallableWrapper&) = default;
    CallableWrapper(CallableWrapper&&) noexcept = default;
    CallableWrapper& operator=(const CallableWrapper&) = delete; 
    CallableWrapper& operator=(CallableWrapper&&) = delete;

    void operator()() const { w_(); }
    bool is_centinel() const { return centinel_; }

    private:
    explicit CallableWrapper() : centinel_{true} {}
    Callable w_;
    const bool centinel_{false};
};

} // namespace detail

/// \brief Class that accepts Callables and executes them asynchronously.
///
/// \tparam DestructionPolicy
template <typename DestructionPolicy = policies::DetachOnDestruct>
class ThreadPool
{
    public:
    using callable_t = detail::CallableWrapper::Callable;

    /// \brief Construct a threadpool with `count` worker threads
    ///
    /// \param count number of threads
    explicit ThreadPool(size_t count);

    /// \name Special functions
    /// \{
    ~ThreadPool();
    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;
    ThreadPool(ThreadPool&&) = delete;
    ThreadPool& operator=(ThreadPool&&) = delete;
    /// \}

    /// \brief Submit a new function for execution
    ///
    /// \param callable void(void) function to be executed asynchronously
    ///
    /// \return True if scheduling was successful, false if the queue is full and no more work can be scheduled.
    bool submit(callable_t callable);

    /// \brief Clear all pending work and shut down the workers.
    void abort();

    /// \brief Complete all pending work and shut down the workers.
    void join();

    private:
    using queue_t = ThreadSafeQueue<detail::CallableWrapper>;

    /// \brief Attach a thread to the queue and start listening for incoming submitted work.
    void do_work();

    std::atomic_int64_t ready_{0};
    std::shared_ptr<std::atomic_bool> reject_elements_{std::make_shared<std::atomic_bool>(false)};
    std::shared_ptr<std::atomic_bool> aborted_{std::make_shared<std::atomic_bool>(false)};
    std::shared_ptr<std::atomic_bool> destroyed_{std::make_shared<std::atomic_bool>(false)};
    std::shared_ptr<queue_t> incoming_;
    std::list<ThreadGuard<DestructionPolicy>> threads_;
};

} // namespace coreutil
} // namespace foundation
} // namespace splitio

#endif
