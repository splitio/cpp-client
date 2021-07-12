#ifndef SPLITIO_FOUNDATION_MPSPP_LOOP_HPP
#define SPLITIO_FOUNDATION_MPSPP_LOOP_HPP

#include <chrono>
#include <atomic>
#include <memory>
#include <queue>
#include <thread>
#include <mutex>
#include <condition_variable>

#include <splitio/foundation/mpspp/clocks.hpp>
#include <splitio/foundation/mpspp/heap.hpp>
#include <splitio/foundation/mpspp/fdtracker.hpp>
#include <splitio/foundation/mpspp/selectw.hpp>
#include <splitio/foundation/mpspp/selfpipe.hpp>
#include <splitio/foundation/coreutil/tsstack.hpp>
#include <splitio/foundation/coreutil/tsqueue.hpp>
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
    using ShutdownHandler = std::function<void()>;
    using FDHandler = FileDescriptorEvent::Handler;
    using FDEventHandle = FDTracker::HandlePointer;
    using FDEventPointer = FDTracker::EventPointer;
    using TimerHandler = TimerEvent::Handler;
    using TimerEventHandle = TimerEventTracker::HandlePointer;
    using TimerEventPointer = TimerEventTracker::EventPointer;
    using Duration = std::chrono::steady_clock::duration;

    /// \brief  class constructor
    ///
    /// \param logger   Logger instance
    explicit EventLoop(logging::Logger logger);

    /// \name Special functions
    /// \{
    ~EventLoop(); // = default;
    EventLoop(const EventLoop&) = delete;
    EventLoop& operator=(const EventLoop&) = delete;
    EventLoop(EventLoop&&) = delete;
    EventLoop& operator=(EventLoop&&) = delete;
    /// \}

    /// \brief  Schedule a timer event
    ///
    /// \param delay    How long till the handler is called
    /// \param handler  What to do when the timer expires
    ///
    /// \return Handle for timer manipulation
    TimerEventHandle setup_timer(Duration delay, TimerHandler handler, bool repeatable = false);

    /// \brief  Start tracking (or update) an FD
    ///
    /// \param handle   FD/Socket to track
    /// \param read     Whether we want our handler to be invoked when the FD is ready to be read from
    /// \param write    Whether we want our handler to be invoked when the FD is ready to be written to
    /// \param handler  What to do
    ///
    /// \return Handle for event manipulation
    FDEventHandle setup_fd(platform::Handle handle, bool read, bool write, FDHandler handler);

    /// \brief  Stop tracking a particular FD
    ///
    /// \param handle   rvalue ref (it's a unique_ptr, requires resinging ownsership fo the handle)
    void teardown_fd(FDEventHandle&& handle);

    /// \brief  Cancel a timer
    ///
    /// \param handle   rvalue ref (it's a unique_ptr, requires resinging ownsership fo the handle)
    void teardown_timer(TimerEventTracker::HandlePointer&& handle);

    /// \brief  Submit an async task to be executed in the loop thread immediately
    ///
    /// \param  submittable task to be executed
    void submit(Submittable task);

    /// \brief  start executing the loop
    void start();

    /// \brief  stop execution of the loop
    ///
    /// \param blocking whether to block until the loop has finished
    void stop(bool blocking);

    /// \brief   get the id where the event loop is running.
    ///
    /// \return  the thread if where .start() was called.
    std::thread::id running_thread_id() const;

    /// \brief   Defer a task that will be called when the event loop is 
    ///
    /// \param   task
    void on_shutdown(ShutdownHandler handler);

    private:
    /// \brief  perform a single loop iteration
    void loop();

    /// \brief  initialize the loop
    void initialize();

    /// \brief  call handlers for all pending events
    void invoke_pending_handlers();

    /// \brief   Invoke all shutdown handlers in reverse order as they were added
    void invoke_shutdown_handlers();

    /// \brief  call all submitted async functions
    void invoke_async();

    struct Flags {
        bool single_iteration{false};
    };

    // dependencies
    backend::SelectWrapper select_wrapper_;
    detail::LoopClocks clocks_;
    FDTracker fds_;
    TimerEventTracker timers_;
    coreutil::ThreadSafeQueue<Submittable> incoming_;
    coreutil::ThreadSafeStack<ShutdownHandler> on_shutdown_;
    internal::SelfPipe sp_;
    logging::Logger logger_;

    // Setup & configuration
    Flags flags_;

    // Loop status
    std::atomic_bool loop_done_;
    std::size_t active_event_count_;
    std::size_t iteration_count_;
    std::thread::id thread_id_;

    // Loop shutdown control
    std::mutex shutdown_mutex_;
    std::condition_variable shutdown_waiter_;
    std::shared_ptr<std::atomic_bool> shutdown_complete_;
};

} // namespace mpspp
} // namespace foundation
} // namespace splitio
#endif
