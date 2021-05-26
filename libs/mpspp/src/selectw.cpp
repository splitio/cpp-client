#include <splitio/foundation/mpspp/selectw.hpp>
#include <algorithm>

namespace splitio {
namespace foundation {
namespace mpspp {
namespace backend {

SelectWrapper::SelectWrapper(logging::Logger logger)
    : logger_{std::move(logger)}
{}

uint8_t inline rw_mask(bool read, bool write)
{
    return (read ? FD_SET_READ : 0) | (write ? FD_SET_WRITE : 0);
}

bool has_read(uint8_t mask)
{
    return (mask & FD_SET_READ) != 0;
}

bool has_write(uint8_t mask)
{
    return (mask & FD_SET_WRITE) != 0;
}

void SelectWrapper::update(platform::Handle handle, bool read, bool write)
{
    const auto new_mask{rw_mask(read, write)};
    const auto old_mask{mirror_[handle]};
    sets_.update(handle, old_mask, new_mask);
    mirror_[handle] = new_mask;
}

void SelectWrapper::remove(platform::Handle handle)
{
    sets_.update(handle, rw_mask(true, true), rw_mask(false, false));
    mirror_.erase(handle);
}

size_t SelectWrapper::poll(FDTracker& fd_tracker, mpspp::detail::GenericDuration timeout)
{
    
    const auto sec{std::chrono::duration_cast<std::chrono::seconds>(timeout)};
    SPLITIO_LOG_TRACE(logger_, "SelectWrapper: sleeping for {} seconds", sec.count());
    timeval tv;
    tv.tv_sec = static_cast<int64_t>(sec.count());
    tv.tv_usec = static_cast<int64_t>(std::chrono::duration_cast<std::chrono::microseconds>(timeout - sec).count());
 
#ifndef _WIN32
    const auto fd_setsize{std::min(fd_tracker.highest_fd(), FD_SETSIZE) + 1}; // ? fd_tracker.max_fd() : FD_SETSIZE;
#else
    const auto fd_setsize{static_cast<int>(0)};
#endif // _WIN32
    const auto res{sets_.select(fd_setsize, &tv)};
    SPLITIO_LOG_DEBUG(logger_, "SelectWrapper: select() return: {}", res);
  
    if (res < 0) {  // Error handling
        const int err = platform::ERRNO();
        SPLITIO_LOG_ERROR(logger_, "SelectWrapper: select() failed with error code: {}", err);

#ifdef _WIN32
        /* select on windows erroneously returns EINVAL when no fd sets have been
         * provided (this is documented). what microsoft doesn't tell you that this bug
         * exists even when the fd sets _are_ provided, so we have to check for this bug
         * here and emulate by sleeping manually.
         * we also get EINVAL when the timeout is invalid, but we ignore this case here
         * and assume that EINVAL always means: you have to wait manually.
         */
        if (res == EINVAL) {
            const auto milliseconds{static_cast<long>(std::chrono::duration_cast<std::chrono::milliseconds>(timeout).count())};
            if (milliseconds) {
                Sleep(1); // We sleep only one millisecond in case we are awaken by an async event
            }
            return 0;
        }
#endif // _WIN32

        switch (err) {
            case EBADF: // NOLINT
                SPLITIO_LOG_CRITICAL(logger_, "SelectWrapper: A bad file descriptor is being tracked. This is a bug :(");
                break;
            case ENOMEM:
                SPLITIO_LOG_CRITICAL(logger_, "SelectWrapper: Select operation failed to allocate memory. Start praying.");
                break;
            case EINTR:
                SPLITIO_LOG_INFO(logger_, "SelectWrapper: select() call interrupted by a signal.");
                break;
        }
        return 0;
    }

    size_t updated_event_count{0};
    for (const auto& fd : fd_tracker) {
        const auto what{sets_.is_set(fd.second->fd())};
        SPLITIO_LOG_TRACE(logger_, "SelectWrapper: Handle: {} Status: {}", fd.second->fd(), what);
        if (what) {
            updated_event_count++;
            fd_tracker.set(fd.second->fd(), (what & FD_SET_READ) != 0, (what & FD_SET_WRITE) != 0);
        }
    }
    return updated_event_count;
}

} // namespace backend
} // namespace mpspp
} // namespace foundation
} // namespace splitio
