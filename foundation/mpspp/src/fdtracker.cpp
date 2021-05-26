#include <splitio/foundation/mpspp/fdtracker.hpp>

#include <memory>
#include <algorithm>

#include <splitio/foundation/backports/memory.hpp>

namespace splitio {
namespace foundation {
namespace mpspp {

FDTracker::FDTracker(logging::Logger logger) :
    logger_{std::move(logger)}
{}

platform::Handle FDTracker::highest_fd() const
{
    return highest_fd_;
}

// For some reason appleclang complains that the handle received by the function above is only used in a
// "const-reference" mode, regardless of the std::move.
// NOLINTNEXTLINE(performance-unnecessary-value-param)
FDTracker::HandlePointer FDTracker::track(platform::Handle handle, FileDescriptorEvent::Handler handler)
{
    auto new_value{std::make_shared<FileDescriptorEvent>(handle, std::move(handler))};
    FDTracker::HandlePointer ret{backports::make_unique<EventHandle<FileDescriptorEvent>>(new_value)};
    const auto existing{tracked_.find(handle)};
    if (existing == tracked_.cend()) {
        tracked_.emplace(handle, std::move(new_value));
    } else {
        existing->second = std::move(new_value);
    }



    /*
    const auto existing{tracked_.insert(std::make_pair(handle, new_value))};
    if (!existing.second) {
        existing.first->second = new_value;
    }
    */
    if (handle > highest_fd_) {
        highest_fd_ = handle;
    }
    return ret;
}

void FDTracker::untrack(HandlePointer&& handle)
{
    handle->exec_if_valid([this](const EventPointer& e) {
            const auto fd{e->fd()};
            tracked_.erase(fd);
            const auto max_it{std::max_element(tracked_.cbegin(), tracked_.cend(), tracked_.value_comp())};
            highest_fd_ = (max_it != tracked_.cend()) ? max_it->first : 0; 
            const auto it = std::find(pending_.begin(), pending_.end(), fd);
            if (it != pending_.end()) {
                pending_.erase(it);
            }
    });
}

void FDTracker::set(platform::Handle handle, bool read, bool write)
{
    const auto it = tracked_.find(handle);
    if (it == tracked_.end()) {
        return;
    }

    it->second->set_status(read, write);
    pending_.push_front(handle);
}

bool FDTracker::has_pending() const
{
    return !pending_.empty();
}

std::shared_ptr<FileDescriptorEvent> FDTracker::pop_pending()
{
    const auto fd{pending_.back()};
    pending_.pop_back();

    const auto it{tracked_.find(fd)};
    if (it == tracked_.end()) {
        SPLITIO_LOG_CRITICAL(logger_, "FileDescriptorTracker: No event associated with Fd: This is a bug. Please report.");
        return std::shared_ptr<FileDescriptorEvent>();
    }

    return it->second;
}

FDTracker::iterator_type FDTracker::begin()
{
    return tracked_.begin();
}

FDTracker::iterator_type FDTracker::end()
{
    return tracked_.end();
}

FDTracker::const_iterator_type FDTracker::cbegin() const
{
    return tracked_.cbegin();
}

FDTracker::const_iterator_type FDTracker::cend() const
{
    return tracked_.cend();
}

} // namespace mpspp
} // namespace foundation
} // namespace splitio
