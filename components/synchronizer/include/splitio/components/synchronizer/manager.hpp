#ifndef SPLITIO_COMPONENTS_SYNC_MANAGER_HPP
#define SPLITIO_COMPONENTS_SYNC_MANAGER_HPP

#include <memory>

#include <splitio/foundation/logging/logging.hpp>
#include <splitio/foundation/backports/memory.hpp>
#include <splitio/components/synchronizer/synchronizer.hpp>
#include <splitio/components/synchronizer/readiness.hpp>

namespace splitio {
namespace components {
namespace synchronizer {

namespace detail {

template<typename Sync, typename Callable>
class Initializer
{
    using sync_ptr_t = std::shared_ptr<Sync>;

    public:

    explicit Initializer(sync_ptr_t sync, Callable on_success) :
        sync_{std::move(sync)},
        on_success_{std::move(on_success)}
    {}

    void operator()(bool success) const
    {
        if (!success) {
            // TODO(mredolatti): This should be executed with a back-off, and instead of scheduling a transfer,
            // we should setup a timer in the event-loop (with the current backoff if any) and schedule the transfer from there.
            // Also: we should ensure that if the Manager is destroyed prior to completion, such timer is canceled. (the http transfers
            // should automatically be cancelled by fetcher's destructors)
            sync_->sync_all(std::move(*this));
            return;
        }
        on_success_();
    }

    private:
    sync_ptr_t sync_;
    Callable on_success_;
};

} // namespace detail

template<typename Sync = Synchronizer<>>
class Manager
{
    template<typename Callable>
    using initializer_t = detail::Initializer<Sync, Callable>;

    using sync_ptr_t = std::shared_ptr<Sync>;
    using readiness_ptr_t = std::unique_ptr<Readiness>;
    using logger_t = foundation::logging::Logger;

    public:

    Manager(logger_t logger, sync_ptr_t sync, bool push_enabled = false) :
        push_enabled_{push_enabled},
        readiness_{foundation::backports::make_unique<Readiness>()},
        synchronizer_{std::move(sync)},
        logger_{std::move(logger)}
    {
        // Because this class is often moved immediately after constructed,
        // it's address might have changed by the time the lambda is executed, so we keep
        // store a pointer to the readiness gates and the logger inside the lambda capture
        auto* readiness{readiness_.get()};
        auto log{logger_};
        auto on_success{[readiness, log]() {
            readiness->set();
            SPLITIO_LOG_INFO(log, "Split SDK is ready!"); //NOLINT
        }};
        synchronizer_->sync_all(initializer_t<decltype(on_success)>{synchronizer_, std::move(on_success)});
    }

    bool block_until_ready(std::chrono::steady_clock::duration how_long)
    {
        readiness_->wait(how_long);
        return readiness_->is_ready();
    }

    Manager() = delete;
    ~Manager() = default;
    Manager(const Manager&) = delete;
    Manager(Manager&&) noexcept = default;
    Manager& operator=(const Manager&) = delete;
    Manager& operator=(Manager&&) = delete;

    private:
    bool push_enabled_{};
    // Readiness uses a CV, which makes this type non-movable. By putting it into a unique-ptr,
    // performance degradation is meaningless and we can move construct this from factory methods and such.
    readiness_ptr_t readiness_;
    sync_ptr_t synchronizer_;
    logger_t logger_;

    void start_polling()
    {
        synchronizer_.start_periodic_fetching();
    }

    void start_streaming()
    {
        // TODO(mredolatti): Implement this
    }

};

} // namespace synchronizer
} // namespace components
} // namespace splitio

#endif
