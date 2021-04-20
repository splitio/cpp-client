#include <splitio/foundation/coreutil/threadpool.hpp>

namespace splitio {
namespace foundation {
namespace coreutil {

template <typename DestructionPolicy>
ThreadPool<DestructionPolicy>::ThreadPool(size_t count) :
    incoming_{[this]() { return aborted_.load(); }}
{
    threads_.reserve(count);
    while (count--) {
        threads_.emplace_back(&ThreadPool::do_work, this);
    }
}

template <typename DestructionPolicy>
ThreadPool<DestructionPolicy>::~ThreadPool()
{
    for (auto& t: threads_) {
        if (t.joinable()) {
            DestructionPolicy::apply(t);
        }
    }
}

template <typename DestructionPolicy>
bool ThreadPool<DestructionPolicy>::submit(ThreadPool::Callable callable)
{
    if (!reject_elements_.load()) {
        incoming_.push(detail::CallableWrapper{std::move(callable)});
        return true;
    }
    return false;
}

template <typename DestructionPolicy>
void ThreadPool<DestructionPolicy>::join()
{
    auto expected{false};
    if (!reject_elements_.compare_exchange_strong(expected, true)) {
        return;
    }

    auto count{threads_.size()};
    while (count--) {
        incoming_.push(detail::CallableWrapper::Centinel());
    }

    for (auto& t : threads_) {
        t.join();
    }
}

template <typename DestructionPolicy>
void ThreadPool<DestructionPolicy>::abort()
{
    reject_elements_.store(true);
    incoming_.update_external_condition([this]() { aborted_.store(true); });
}

template <typename DestructionPolicy>
void ThreadPool<DestructionPolicy>::do_work()
{
    while (true) {
        auto maybe_callable{incoming_.pop()};
        if (!maybe_callable.has_result()) {
            switch (maybe_callable.error()) {
                case QueueStatus::Destroyed: // NOLINT(bugprone-branch-clone)
                    return;
                case QueueStatus::ExternalAwakening:
                    if (aborted_.load()) {
                        return;
                    }
                case QueueStatus::Empty:
                    // This should not happen. In the rare case that it does, just ignore it.
                    continue;
            }
        }

        const auto& work{maybe_callable.result()};
        if (work.is_centinel()) {
            return;
        }
        work();
    }
}

template class ThreadPool<policies::DetachOnDestruct>;

} // namespace coreutil
} // namespace foundation
} // namespace splitio
