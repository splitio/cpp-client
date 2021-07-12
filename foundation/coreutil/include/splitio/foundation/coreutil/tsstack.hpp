#ifndef SPLITIO_FOUNDATION_COREUTIL_TSSTACK_HPP
#define SPLITIO_FOUNDATION_COREUTIL_TSSTACK_HPP

#include <stack>
#include <mutex>

#include <splitio/foundation/coreutil/expected.hpp>

namespace splitio {
namespace foundation {
namespace coreutil {

template<typename T>
class ThreadSafeStack
{

    public:

    enum class Error
    {
        StackEmpty
    };

    using maybe_t = Expected<T, Error>;
    using maybe_err = Unexpected<Error>;

    ThreadSafeStack() = default;
    ~ThreadSafeStack() = default;
    ThreadSafeStack(const ThreadSafeStack&) = delete;
    ThreadSafeStack(ThreadSafeStack&&) noexcept = default;
    ThreadSafeStack& operator=(const ThreadSafeStack&) = delete;
    ThreadSafeStack& operator=(ThreadSafeStack&&) noexcept = default;

    bool empty() const
    {
        std::lock_guard<std::mutex> l{mtx_};
        return data_.empty();
    }

    size_t size() const
    {
        std::lock_guard<std::mutex> l{mtx_};
        return data_.size();
    }

    T& top()
    {
        std::lock_guard<std::mutex> l{mtx_};
        return data_.top();
    }

    template<typename U = T>
    void push(U&& obj)
    {
        std::lock_guard<std::mutex> l{mtx_};
        data_.push(std::forward<U>(obj));
    }

    void pop()
    {
        std::lock_guard<std::mutex> l{mtx_};
        data_.pop();
    }

    maybe_t atomic_pop()
    {
        std::lock_guard<std::mutex> l{mtx_};
        if (data_.empty()) {
            return maybe_t{maybe_err{Error::StackEmpty}};
        }
 
        auto to_ret{maybe_t{std::move(data_.top())}};
        data_.pop();
        return to_ret;
    }

    private:
    mutable std::mutex mtx_;
    std::stack<T> data_;
};

} // namespace coreutil
} // namespace foundation
} // namespace splitio

#endif
