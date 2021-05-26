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

template <typename DestructionPolicy = policies::DetachOnDestruct>
class ThreadPool
{
    public:
    using Callable = std::function<void(void)>;

    explicit ThreadPool(size_t count);
    ~ThreadPool();
    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;
    ThreadPool(ThreadPool&&) = delete;
    ThreadPool& operator=(ThreadPool&&) = delete;

    bool submit(detail::CallableWrapper::Callable callable);
    void abort();
    void join();

    private:
    using queue_t = ThreadSafeQueue<detail::CallableWrapper>;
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
