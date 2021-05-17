#ifndef SPLITIO_FOUNDATION_COREUTIL_SCOPEGUARD_HPP
#define SPLITIO_FOUNDATION_COREUTIL_SCOPEGUARD_HPP

#include <utility>

namespace splitio {
namespace foundation {
namespace coreutil {

template<class Callable>
class ScopeGuard
{
    public:
    explicit ScopeGuard(Callable&& callable) : 
        callable_{std::forward<Callable>(callable)}
        {}

    ~ScopeGuard()
    {
        if (!cancelled_) {
            callable_();
        }
    }

    ScopeGuard() = delete;
    ScopeGuard(const ScopeGuard&) = delete;
    ScopeGuard(ScopeGuard&&) noexcept = default;
    ScopeGuard& operator=(const ScopeGuard&) = delete;
    ScopeGuard& operator=(ScopeGuard&&) = delete;

    void cancel()
    {
        cancelled_ = true; 
    }

    void uncancel()
    {
        cancelled_ = false; 
    }

    private:
    bool cancelled_{false};
    Callable callable_;
};


template<class Callable>
ScopeGuard<Callable> on_scope_exit(Callable&& callable)
{
    return ScopeGuard<Callable>{std::forward<Callable>(callable)};
}

} // namespace coreutil
} // namespace foundation
} // namespace splitio

#endif
