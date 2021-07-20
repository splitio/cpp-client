#ifndef SPLITIO_FOUNDATION_COREUTIL_THREAD_GUARD
#define SPLITIO_FOUNDATION_COREUTIL_THREAD_GUARD

#include <mutex>
#include <thread>
#include <splitio/foundation/backports/type_traits.hpp>

namespace splitio {
namespace foundation {
namespace coreutil {

namespace policies {

/// \name OnDestrcut
///
/// These policies specify what to do with the wrapped thread once the guard is destroyed.
/// Currently we support:
/// - Joining (waiting for completion)
/// - Deteching (leaving the thread run to God's will)
/// - Aborting (Program crashes if a thread exits a scope)
/// \{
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
/// \}

} // namespace policies


/// \brief A Wrapper/Guard object that executes an ation before a Thread goes out of scope.
///
/// \tparam DestroyPolicy What to do with a thread exiting a scope
template<typename DestroyPolicy = policies::DetachOnDestruct>
class ThreadGuard
{
    public:
    using policy_t = DestroyPolicy;

    /// \brief  Forwarding constructor. Creates a thread with the supplied Callable and wraps it (no-arg-version)
    ///
    /// \tparam Callable    Type of the function to be executed by the created thread
    /// \param callable     Function to call
    template<typename Callable, typename = typename std::enable_if<backports::is_invocable<Callable>::value>::type>
    explicit ThreadGuard(Callable&& callable) : // NOLINT(bugprone-forwarding-reference-overload)
        guarded_{std::forward<Callable>(callable)}
    {}

    /// \brief  Forwarding constructor. Creates a thread with the supplied Callable and wraps it (with-args-version)
    ///
    /// \tparam Callable    Type of the function to be executed by the created thread
    /// \tparam Arg         Type of Arguments to pass to the Callable
    /// \param callable     Function to call with supplied arguments
    /// \param args         Arguments that will be passed to the callable
    template<typename Callable, typename... Args, typename = typename std::enable_if<
        backports::is_invocable<Callable, Args...>::value
        && (sizeof...(Args) > 0)>::type>
    explicit ThreadGuard(Callable&& callable, Args&& ...args) : // NOLINT(bugprone-forwarding-reference-overload)
        guarded_{std::forward<Callable>(callable), std::forward<Args...>(args...)}
    {}

    /// \brief Destructor that will call the OnDestruct policy if the thread is still joinable.
    ~ThreadGuard()
    {
        std::lock_guard<std::mutex> l{join_guard_};
        if (guarded_.joinable()) {
            policy_t::apply(guarded_);
        }
    }

    /// \brief   Non-trivial move constructor
    ///
    /// \param   other  instance to move from
    ThreadGuard(ThreadGuard&& other) noexcept :
        join_guard_{}
    {
        std::lock_guard<std::mutex> l{other.join_guard_};
        guarded_ = std::move(other.guarded_);
    }

    /// \name deleted Special functions
    /// \{
    ThreadGuard(const ThreadGuard&) = delete;
    ThreadGuard& operator=(const ThreadGuard&) = delete;
    ThreadGuard& operator=(ThreadGuard&&) = delete;
    /// \}

    /// \brief Join the wrapped thread
    void join()
    {
        std::lock_guard<std::mutex> l{join_guard_};
        if (guarded_.joinable()) {
            guarded_.join();
        }
    }

    /// \brief Detach the wrapped thread
    void detach()
    {
        std::lock_guard<std::mutex> l{join_guard_};
        if (guarded_.joinable()) {
            guarded_.detach();
        }
    }

    private:
    std::thread guarded_;
    std::mutex join_guard_;
};

} // namespace coreutil
} // namespace foundation
} // namespace splitio

#endif
