#include <splitio/foundation/mpspp/event.hpp>

namespace splitio {
namespace foundation {
namespace mpspp {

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
    read_ready_ = read;
    write_ready_ = write; 
}

platform::Handle FileDescriptorEvent::fd() const
{
    return fd_;
}

// TimerEvent definitions
TimerEvent::TimerEvent(TimerEvent::TimePoint now, TimerEvent::Duration after, bool repeatable, Handler handler) :
    at_{now + after},
    after_{after},
    repeatable_{repeatable},
    handler_{std::move(handler)}
{}

std::chrono::steady_clock::time_point TimerEvent::at() const 
{
    return at_; 
}

bool TimerEvent::repeatable() const
{ 
    return repeatable_; 
}

void TimerEvent::regenerate()
{
    at_ += after_;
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

} // namespace mpspp
} // namespace foundation
} // namespace splitio
