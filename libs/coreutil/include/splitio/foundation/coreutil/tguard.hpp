#ifndef SPLITIO_FOUNDATION_COREUTIL_THREAD_GUARD
#define SPLITIO_FOUNDATION_COREUTIL_THREAD_GUARD

/* TRATIS - MOVE SOMEWHERE ELSE */

#include <type_traits>
#include <functional>
template <typename F, typename... Args>
struct is_invocable : // NOLINT
    std::is_constructible<
        std::function<void(Args ...)>,
        std::reference_wrapper<typename std::remove_reference<F>::type>
    >
{};

template <typename R, typename F, typename... Args>
struct is_invocable_r : // NOLINT
    std::is_constructible<
        std::function<R(Args ...)>,
        std::reference_wrapper<typename std::remove_reference<F>::type>
    >
{};

/* END TRAITS */

#include <mutex>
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

    template<typename Callable, typename = typename std::enable_if<std::is_constructible<std::thread, Callable>::value>::type>
    explicit ThreadGuard(Callable&& callable) : // NOLINT(bugprone-forwarding-reference-overload)
        guarded_{std::forward<Callable>(callable)}
    {}

    template<typename Callable, typename... Args, typename = typename std::enable_if<std::is_constructible<std::thread, Callable, Args...>::value>::type>
    explicit ThreadGuard(Callable&& callable, Args&& ...args) : // NOLINT(bugprone-forwarding-reference-overload)
        guarded_{std::forward<Callable>(callable), std::forward<Args...>(args...)}
    {}

    ~ThreadGuard()
    {
        std::lock_guard<std::mutex> l{join_guard_};
        if (guarded_.joinable()) {
            std::cout << "APPLYING POLICY\n";
            policy_t::apply(guarded_);
        }
    }

    void join()
    {
        std::lock_guard<std::mutex> l{join_guard_};
        if (guarded_.joinable()) {
            guarded_.join();
        }
    }

    void detach()
    {
        std::lock_guard<std::mutex> l{join_guard_};
        if (guarded_.joinable()) {
            guarded_.detach();
        }
    }

    // disabled functions
    ThreadGuard(const ThreadGuard&) = delete;
    ThreadGuard(ThreadGuard&&) noexcept = default;
    ThreadGuard& operator=(const ThreadGuard&) = delete;
    ThreadGuard& operator=(ThreadGuard&&) = delete;
    private:
    std::thread guarded_;
    std::mutex join_guard_;
};

} // namespace coreutil
} // namespace foundation
} // namespace splitio

#endif
