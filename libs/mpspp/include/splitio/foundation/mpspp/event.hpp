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

    bool is_pending() const { return pending_; }
    void set_pending_status(bool pending) { pending_ = pending; }

    protected:
    BaseEvent() = default;

    private:
    bool pending_{false};
};

class FileDescriptorEvent : public BaseEvent
{
    public:
    using Handler = std::function<void(bool, bool)>;

    FileDescriptorEvent(platform::Handle fd, Handler handler) : fd_{fd}, handler_{std::move(handler)} {}
    FileDescriptorEvent() = delete;
    ~FileDescriptorEvent() override = default;
    FileDescriptorEvent(const FileDescriptorEvent&) = delete;
    FileDescriptorEvent& operator=(const FileDescriptorEvent&) = delete;
    FileDescriptorEvent(FileDescriptorEvent&&) = default;
    FileDescriptorEvent& operator=(FileDescriptorEvent&&) = default;

    bool is_ready_to_read() const;
    bool is_ready_to_write() const;
    void set_status(bool read, bool write);
    bool invoke_handler() override;
    platform::Handle fd() const;

    private:
    platform::Handle fd_;
    bool read_ready_{false};
    bool write_ready_{false};

    Handler handler_;
};

class TimerEvent : public BaseEvent
{
    public:
    using Handler = std::function<void(void)>;
    using TimePoint = std::chrono::steady_clock::time_point;
    using Duration = std::chrono::steady_clock::duration;

    TimerEvent(TimePoint now, Duration after, bool repeatable, Handler handler);
    ~TimerEvent() override = default;
    TimerEvent(const TimerEvent&) = delete;
    TimerEvent(TimerEvent&&) = default;
    TimerEvent& operator=(const TimerEvent&) = delete;
    TimerEvent& operator=(TimerEvent&&) = default;

    bool invoke_handler() override;
    std::chrono::steady_clock::time_point at() const;
    bool repeatable() const;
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
