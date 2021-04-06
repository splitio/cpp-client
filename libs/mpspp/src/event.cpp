#include <splitio/foundation/mpspp/event.hpp>

namespace splitio {
namespace foundation {
namespace mpspp {

// TimerEvent definitions
TimerEvent::TimerEvent(std::chrono::steady_clock::time_point when, bool repeatable, Handler handler) :
    at_{when},
    repeatable_{repeatable},
    handler_{std::move(handler)}
{}

std::chrono::steady_clock::time_point TimerEvent::at() const 
{
    return at_; 
}

detail::GenericDuration TimerEvent::repeat() const
{ 
    return repeat_; 
}

bool TimerEvent::operator<(const TimerEvent& rhs) const
{
    return at_ < rhs.at_;
}

bool TimerEvent::invoke_handler()
{
    handler_();
    return true; // TODO(mredolatti): do we need this?
}

void TimerEvent::reset()
{
    at_ += repeat_;
}

// Periodic Event definitions
bool PeriodicEvent::operator<(const PeriodicEvent& rhs) const
{
    return at_ < rhs.at_;
}

// FileDescriptorEvent definitions
bool FileDescriptorEvent::invoke_handler()
{
    handler_(read_ready_, write_ready_);
    read_ready_ = false;
    write_ready_ = false;
    return true;
}

bool FileDescriptorEvent::is_ready_to_read() const 
{
    return read_ready_; 
}

bool FileDescriptorEvent::is_ready_to_write() const 
{
    return write_ready_; 
}

void FileDescriptorEvent::set_status(bool read, bool write)
{ 
    read_ready_ = read; write_ready_ = write; 
}

platform::Handle FileDescriptorEvent::fd() const
{
    return fd_;
}

} // namespace mpspp
} // namespace foundation
} // namespace splitio
