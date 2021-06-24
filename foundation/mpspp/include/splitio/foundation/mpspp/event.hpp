#ifndef __MPSPP_EVENT_HPP
#define __MPSPP_EVENT_HPP

#include <splitio/foundation/mpspp/platform.hpp>
#include <splitio/foundation/mpspp/clocks.hpp>

#include <chrono>
#include <atomic>
#include <functional>
#include <utility>

namespace splitio {
namespace foundation {
namespace mpspp {

/// \brief  
class BaseEvent
{
    public:
    /// \brief  Special functions deleted in purely virtual class
    /// \{
    BaseEvent(const BaseEvent&) = default;
    BaseEvent(BaseEvent&&) noexcept = default;
    BaseEvent& operator=(const BaseEvent&) = delete;
    BaseEvent& operator=(BaseEvent&&) noexcept = default;
    /// \}

    /// \brief	Virtual destructor
    virtual ~BaseEvent() noexcept = default;

    /// \brief	Virtual function to invoke handlers. to be implemented by each event.
    virtual bool invoke_handler() = 0;

    /// \brief  returns whether the event is pending
    ///
    /// \return true if the event is pending 
    bool is_pending() const { return pending_; }

    /// \brief  update the pending status
    ///
    /// \param pending  new status
    void set_pending_status(bool pending) { pending_ = pending; }

    protected:
    BaseEvent() = default;

    private:
    bool pending_{false};
};

/// \brief File descriptor event class
class FileDescriptorEvent : public BaseEvent
{
    public:
    using Handler = std::function<void(bool, bool)>;

    /// \brief  Construct a file-descriptor event
    ///
    /// \param fd       File descriptor to track
    /// \param handler  Handler function associated to a change in the fd
    FileDescriptorEvent(platform::Handle fd, Handler handler) : fd_{fd}, handler_{std::move(handler)} {}

    /// \name Special functions
    /// \{
    FileDescriptorEvent() = delete;
    ~FileDescriptorEvent() override = default;
    FileDescriptorEvent(const FileDescriptorEvent&) = delete;
    FileDescriptorEvent& operator=(const FileDescriptorEvent&) = delete;
    FileDescriptorEvent(FileDescriptorEvent&&) = default;
    FileDescriptorEvent& operator=(FileDescriptorEvent&&) = default;
    /// \}

    /// \brief  Returns whether the FD can be read from without blocking
    ///
    /// \return true if ready to read
    bool is_ready_to_read() const;

    /// \brief  Returns whether the FD can be written to withour blocking
    ///
    /// \return true if ready to write
    bool is_ready_to_write() const;

    /// \brief  Update read/write status
    ///
    /// \param read     whether we're ready to be read from
    /// \param write    whether we're ready to be written to
    void set_status(bool read, bool write);

    /// \brief  Call associated handler
    ///
    /// \return ?
    bool invoke_handler() override;

    /// \brief  Get the associated FD
    ///
    /// \return platform-specific FD (int in posix, SOCKET in win32)
    platform::Handle fd() const;

    private:
    platform::Handle fd_;
    bool read_ready_{false};
    bool write_ready_{false};

    Handler handler_;
};

/// \brief  Timer event class
class TimerEvent : public BaseEvent
{
    public:
    using Handler = std::function<void(void)>;
    using TimePoint = std::chrono::steady_clock::time_point;
    using Duration = std::chrono::steady_clock::duration;

    /// \brief Class constructor
    ///
    /// \param now          Current time
    /// \param after        When to trigger the delayed event
    /// \param repeatable   Whether the timer should be repeated every (after - now) 
    /// \param handler      What to execute when the timer gets triggered
    TimerEvent(TimePoint now, Duration after, bool repeatable, Handler handler);

    /// \name Special functions
    /// \{
    ~TimerEvent() override = default;
    TimerEvent(const TimerEvent&) = default;
    TimerEvent(TimerEvent&&) = default;
    TimerEvent& operator=(const TimerEvent&) = delete;
    TimerEvent& operator=(TimerEvent&&) = default;
    /// \}

    /// \brief  Invoke the associated handle
    ///
    /// \return ?
    bool invoke_handler() override;

    /// \brief  When is the timer's next expiration
    ///
    /// \return time_point of hte next expiration
    std::chrono::steady_clock::time_point at() const;

    /// \brief  Whether the timer should be repeated or fired only once
    ///
    /// \return true if the timer is repeatable
    bool repeatable() const;

    /// \brief  Regenerate a repeatable timer to setup the new expiration
    ///
    /// Repeatable timers should have it's expiration time resetted periodically.
    /// this function updates the time_point returned by `at()` to match the next expiration time.
    /// Nothing is done if the timer is not repeatable.
    ///
    /// \return Void
    void regenerate();

    /// \brief  Whether the timer expires earlier than another one
    ///
    /// \param rhs Timer to compare to
    ///
    /// \return true if this timer expires earlier than rhs
    bool operator<(const TimerEvent& rhs) const;

    private:
    TimePoint at_;
    Duration after_;
    bool repeatable_{false};
    Handler handler_;
};

} // namespace mpspp
} // namespace foundation
} // namespace splitio
#endif
