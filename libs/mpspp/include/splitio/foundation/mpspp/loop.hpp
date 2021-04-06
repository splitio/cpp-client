#ifndef SMPSPP_LOOP_HPP
#define SMPSPP_LOOP_HPP

#include <chrono>
#include <atomic>
#include <memory>
#include <queue>
#include <thread>
#include <list>

#include <splitio/foundation/mpspp/time.hpp>
#include <splitio/foundation/mpspp/heap.hpp>
#include <splitio/foundation/mpspp/fdtracker.hpp>
#include <splitio/foundation/mpspp/selectw.hpp>
#include <splitio/foundation/mpspp/selfpipe.hpp>
#include <splitio/foundation/mpspp/tsqueue.hpp>
#include <splitio/foundation/mpspp/eventhandle.hpp>
#include <splitio/foundation/mpspp/tetracker.hpp>

#include <splitio/foundation/logging/logging.hpp>

namespace splitio {
namespace foundation {
namespace mpspp {

namespace detail {
constexpr const std::chrono::milliseconds MaxBlockTime{59743};
constexpr const std::chrono::microseconds MinSelectWaitTime{1};
} // namespace detail

class EventLoop
{
    public:

    // Types
    using Submittable = std::function<void(EventLoop&)>;
    using FDHandler = FileDescriptorEvent::Handler;
    using FDEventHandle = FDTracker::HandlePointer;
    using FDEventPointer = FDTracker::EventPointer;
    using TimerHandler = TimerEvent::Handler;
    using TimerEventHandle = TimerEventTracker::HandlePointer;
    using TimerEventPointer = TimerEventTracker::EventPointer;
    using Duration = std::chrono::steady_clock::duration;

    // Special members
    explicit EventLoop(logging::Logger logger);
    ~EventLoop() = default;
    EventLoop(const EventLoop&) = delete;
    EventLoop& operator=(const EventLoop&) = delete;
    EventLoop(EventLoop&&) = delete;
    EventLoop& operator=(EventLoop&&) = delete;

    // User API
    TimerEventHandle setup_timer(Duration delay, TimerHandler handler);
    FDEventHandle setup_fd(platform::Handle handle, bool read, bool write, FDHandler handler);
    void teardown_fd(FDEventHandle&& handle);
    void teardown_timer(TimerEventTracker::HandlePointer&& handle);
    void submit(Submittable);
    void start();

    private:
    void loop();
    void initialize();
    std::pair<Duration, Duration> calculate_times();
    void invoke_pending_handlers();
    void invoke_async();

    struct Flags {
        bool single_iteration{false};
    };

    // dependencies
    backend::SelectWrapper select_wrapper_;
    logging::Logger logger_;
    TimerEventTracker timers_;
    util::ThreadSafeQueue<Submittable> incoming_;
    FDTracker fds_;
    internal::SelfPipe sp_;

    // Setup & configuration
    Flags flags_;

    // Loop status
    std::atomic_bool loop_done_;
    std::size_t active_event_count_;
    std::size_t iteration_count_;

    detail::TimeTracker time_tracker_;
    Duration timeout_blocktime_;
    std::chrono::system_clock::duration io_blocktime_;

};

} // namespace mpspp
} // namespace foundation
} // namespace splitio
#endif /* ifndef SMPSPP */
