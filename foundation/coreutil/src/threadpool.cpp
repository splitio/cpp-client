#include <splitio/foundation/coreutil/threadpool.hpp>

namespace splitio {
namespace foundation {
namespace coreutil {

namespace detail {
class StatusCheck
{
    public:
    StatusCheck(std::shared_ptr<std::atomic_bool> aborted, std::shared_ptr<std::atomic_bool> destroyed) :
        aborted_{std::move(aborted)},
        destroyed_{std::move(destroyed)}
    {}

    bool operator()()
    {
        return aborted_->load() || destroyed_->load();
    }

    private:
    std::shared_ptr<std::atomic_bool> aborted_;
    std::shared_ptr<std::atomic_bool> destroyed_;
};
} // namespace detail

template <typename DestructionPolicy>
ThreadPool<DestructionPolicy>::ThreadPool(size_t count) :
    incoming_{std::make_shared<ThreadPool<DestructionPolicy>::queue_t>(detail::StatusCheck{aborted_, destroyed_})}
{
//    threads_.reserve(count);
    while (count--) {
        threads_.emplace_back(&ThreadPool::do_work, this);
    }

    // wait until all threads have initialized, otherwise, if the threadpool is destroyed too soon,
    // worker threads might not have initialized their basic status flags and crap out.
   while (ready_.load() != threads_.size()); 
}

// This method may only throw if the queue's mutex isn't initialized
// (which is not the case, since it's initialized upon construction).
// For that reason we can safely ignore the warning
template <typename DestructionPolicy>
ThreadPool<DestructionPolicy>::~ThreadPool() //NOLINT(bugprone-exception-escape)
{
    incoming_->update_external_condition([this]() { destroyed_->store(true); });
}

template <typename DestructionPolicy>
bool ThreadPool<DestructionPolicy>::submit(ThreadPool::callable_t callable)
{
    if (!reject_elements_->load()) {
        incoming_->push(detail::CallableWrapper{std::move(callable)});
        return true;
    }
    return false;
}

template <typename DestructionPolicy>
void ThreadPool<DestructionPolicy>::join()
{
    auto expected{false};
    if (!reject_elements_->compare_exchange_strong(expected, true)) {
        return;
    }

    auto count{threads_.size()};
    while (count--) {
        incoming_->push(detail::CallableWrapper::Centinel());
    }

    for (auto& t : threads_) {
        t.join();
    }
}

template <typename DestructionPolicy>
void ThreadPool<DestructionPolicy>::abort()
{
    reject_elements_->store(true);
    incoming_->update_external_condition([this]() { aborted_->store(true); });
}

template <typename DestructionPolicy>
void ThreadPool<DestructionPolicy>::do_work() // NOLINT - TODO(mredolatti): See if we can simplify this horrible thing
{
    // In case we get detached and the threadpool gets destroyed,
    // we need to keep references to the queue and it's associated status variasbles
    auto destroyed_ref{destroyed_};
    auto aborted_ref{aborted_};
    auto incoming_ref{incoming_};
    ready_.fetch_add(1);

    while (true) {
        auto maybe_callable{incoming_ref->pop()};
        if (!maybe_callable.has_result()) {
            switch (maybe_callable.error()) {
                case QueueStatus::Destroyed: // NOLINT(bugprone-branch-clone)
                    return;
                case QueueStatus::ExternalAwakening:
                    if (aborted_ref->load()) {
                        return;
                    }

                    if (!destroyed_ref->load()) { // wtf!
                        continue;
                    }

                    // Drain the queue and then return
                    while (incoming_ref->has_items()) {
                        auto maybe{incoming_ref->pop_if_not_empty()};
                        if (maybe.has_result() && !maybe.result().is_centinel()) {
                            maybe.result();
                        }
                    }
                    return;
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
template class ThreadPool<policies::JoinOnDestruct>;
template class ThreadPool<policies::AbortOnDestruct>;

} // namespace coreutil
} // namespace foundation
} // namespace splitio
