#ifndef SPLITIO_FOUNDATION_COREUTIL_SCOPEGUARD_HPP
#define SPLITIO_FOUNDATION_COREUTIL_SCOPEGUARD_HPP

#include <utility>

namespace splitio {
namespace foundation {
namespace coreutil {

/// \brief  Simple RAII class that schedules a Callable to be executed when the current scope exits.
///
/// This class is meant to be used to `defer` some piece of code to be executed when the scope exists,
/// regardless on how it exists (early, return, exceptions, etc)
///
/// \tparam Callable Type of the callback to execute when the scope terminates.
template<class Callable>
class ScopeGuard
{
    public:
    /// \brief  Construct a ScopeGuard from a callable.
    ///
    /// \param  callable function to call when the scope terminates
    explicit ScopeGuard(Callable&& callable) : 
        callable_{std::forward<Callable>(callable)}
        {}

    /// \brief  Destructor in charge of executing such code
    ~ScopeGuard()
    {
        if (!cancelled_) {
            callable_();
        }
    }

    /// \name Special functions (default and deletes)
    /// \{
    ScopeGuard() = delete;
    ScopeGuard(const ScopeGuard&) = delete;
    ScopeGuard(ScopeGuard&&) noexcept = default;
    ScopeGuard& operator=(const ScopeGuard&) = delete;
    ScopeGuard& operator=(ScopeGuard&&) = delete;
    /// \}

    /// \brief Cancel the execution of this scope guard (nothing will be done)
    void cancel()
    {
        cancelled_ = true; 
    }

    /// \brief Uncancel a cancelled scope_guard :D 
    void uncancel()
    {
        cancelled_ = false; 
    }

    private:
    bool cancelled_{false};
    Callable callable_;
};


/// \brief Helper function to create a scope guard out of a Callable.
///
/// Since Class-Argument template deduction is not really avaialbe in C++11, this function
/// takes advantage of deduction at a function level, and uses the deducted argument to create
/// the desired ScopeGuard object
///
/// \tparam Callable    Type of the callable
/// \param callable     Function to execute
///
/// \return A ScopeGuard that executes Callback when destroyed.
template<class Callable>
ScopeGuard<Callable> on_scope_exit(Callable&& callable)
{
    return ScopeGuard<Callable>{std::forward<Callable>(callable)};
}

} // namespace coreutil
} // namespace foundation
} // namespace splitio

#endif
