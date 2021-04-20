#ifndef SPLITIO_FOUNDATION_COREUTIL_THREADPOOL
#define SPLITIO_FOUNDATION_COREUTIL_THREADPOOL

#include <atomic>
#include <functional>
#include <thread>
#include <vector>

#include <splitio/foundation/coreutil/tsqueue.hpp>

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

namespace policies {

class JoinOnDestruct
{
    public:
    static void apply(std::thread& t) { t.join(); }
    private:
    JoinOnDestruct() = default;
};

class DetachOnDestruct
{
    public:
    static void apply(std::thread& t) { t.detach(); }
    private:
    DetachOnDestruct() = default;
};

class AbortOnDestruct
{
    public:
    static void apply(std::thread& t) { (void)t; }
    private:
    AbortOnDestruct() = default;
};

} // namespace policies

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
    void do_work();
    std::atomic_bool reject_elements_{false};
    std::atomic_bool aborted_{false};
    std::vector<std::thread> threads_;
    ThreadSafeQueue<detail::CallableWrapper> incoming_;
};

} // namespace coreutil
} // namespace foundation
} // namespace splitio

#endif
