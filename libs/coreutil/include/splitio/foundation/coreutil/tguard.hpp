#ifndef SPLITIO_FOUNDATION_COREUTIL_THREAD_GUARD
#define SPLITIO_FOUNDATION_COREUTIL_THREAD_GUARD

#include <thread>
#include <iostream>

namespace splitio {
namespace foundation {
namespace coreutil {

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


template<typename DestroyPolicy = policies::DetachOnDestruct>
class ThreadGuard
{
    public:
    using policy_t = DestroyPolicy;

    template<typename Callable>
    explicit ThreadGuard(Callable&& callable) : // NOLINT(bugprone-forwarding-reference-overload)
        guarded_{std::forward<Callable>(callable)}
    {}

    template<typename Callable, typename... Args>
    explicit ThreadGuard(Callable&& callable, Args&& ...args) : // NOLINT(bugprone-forwarding-reference-overload)
        guarded_{std::forward<Callable>(callable), std::forward<Args...>(args...)}
    {}

    ~ThreadGuard()
    {
        if (guarded_.joinable()) {
            std::cout << "APPLYING POLICY\n";
            policy_t::apply(guarded_);
        }
    }

    void join()
    {
        guarded_.join();
    }

    void detach()
    {
        guarded_.detach();
    }

    // disabled functions
    ThreadGuard(const ThreadGuard&) = delete;
    ThreadGuard(ThreadGuard&&) noexcept = default;
    ThreadGuard& operator=(const ThreadGuard&) = delete;
    ThreadGuard& operator=(ThreadGuard&&) = delete;
    private:
    std::thread guarded_;
};

} // namespace coreutil
} // namespace foundation
} // namespace splitio

#endif
