#ifndef __MPSPSS_FD_TRACKER
#define __MPSPSS_FD_TRACKER

#include <unordered_map>
#include <map>
#include <deque>
#include <functional>
#include <memory>

#include <splitio/foundation/mpspp/event.hpp>
#include <splitio/foundation/mpspp/eventhandle.hpp>
#include <splitio/foundation/logging/logging.hpp>

namespace splitio {
namespace foundation {
namespace mpspp {

/// \brief FileDescriptor/Sockets tracker class.
///
/// This class is meant to be used for non-blocking SO backends to keep track of FD statuses
class FDTracker
{
    public:

    using EventPointer = std::shared_ptr<FileDescriptorEvent>;
    using HandlePointer = std::unique_ptr<EventHandle<FileDescriptorEvent>>;

    private:
    using FDMap = std::map<platform::Handle, EventPointer>;

    public:
    using iterator_type = FDMap::iterator;
    using const_iterator_type = FDMap::const_iterator;

    /// \brief Main constructor
    ///
    /// \param logger   Logger instance
    explicit FDTracker(logging::Logger logger);

    /// \name   Special functions
    /// \{
    FDTracker() = delete;
    ~FDTracker() = default;
    FDTracker(const FDTracker&) = default;
    FDTracker(FDTracker&&) = default;
    FDTracker& operator=(const FDTracker&) = default;
    FDTracker& operator=(FDTracker&&) = default;
    /// \}

    /// \brief  Tracked file desciptor with the highest number (meant for linux/select)
    ///
    /// \return The number of the highest socket/fd
    platform::Handle highest_fd() const;

    /// \brief  Track a specific file descriptor/SOCKET and associate a handler to it
    ///
    /// \param handle   FD/Socket
    /// \param handler  Action associated to the FD/Socket
    ///
    /// \return a Unique pointer to the newly tracked File descriptor
    HandlePointer track(platform::Handle handle, FileDescriptorEvent::Handler handler);

    /// \brief  Untrack a file-descriptor
    ///
    /// \param  handle  Rvalue reference to the handle (it's a uniqe_ptr, ownsership must be resigned)
    void untrack(HandlePointer&& handle);

    /// \brief  Set whether a specific FD is ready to be read from or written to
    ///
    /// \param handle   Raw platform handler to update it's status
    /// \param read     new read status
    /// \param write    new write status
    void set(platform::Handle handle, bool read, bool write);

    /// \brief  Returns whether we have any pending events among the tracked ones
    ///
    /// \return true if we have any pending events
    bool has_pending() const;

    /// \brief  Take a pending event from the queue and return a ptr to it
    ///
    /// \return A pointer to a pending event if there's one. Empty pointer otherwise
    EventPointer pop_pending();

    /// \name Iterator specific functions
    /// \{
    iterator_type begin();
    iterator_type end();
    const_iterator_type cbegin() const;
    const_iterator_type cend() const;
    /// \}
 
    private:
    platform::Handle highest_fd_{0};
    FDMap tracked_;
    std::deque<platform::Handle> pending_;
    logging::Logger logger_;
};
} // namespace mpspp
} // namespace foundation
} // namespace splitio

#endif
