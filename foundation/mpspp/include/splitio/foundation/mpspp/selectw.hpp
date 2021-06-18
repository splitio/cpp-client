#ifndef SPLITIO_FOUNDATION_MPSPP_SELECTW_HPP
#define SPLITIO_FOUNDATION_MPSPP_SELECTW_HPP

#include <chrono>

#include <splitio/foundation/mpspp/platform.hpp>
#include <splitio/foundation/mpspp/clocks.hpp>
#include <splitio/foundation/mpspp/fdtracker.hpp>

#include <splitio/foundation/logging/logging.hpp>

namespace splitio {
namespace foundation {
namespace mpspp {
namespace backend {

class SelectWrapper
{
    public:
    static constexpr const std::chrono::microseconds MinWaitTime{1};

    /// \brief  Class Constructor
    ///
    /// \param logger   Logger instance
    explicit SelectWrapper(logging::Logger logger);

    /// \name Special functions
    /// \{
    ~SelectWrapper() = default; // TODO(mredolatti): check this!
    SelectWrapper(const SelectWrapper&) = delete;
    SelectWrapper(SelectWrapper&&) = default;
    SelectWrapper& operator=(const SelectWrapper&) = delete;
    SelectWrapper& operator=(SelectWrapper&&) = default;
    /// \}

    /// \brief  Update what events we're interested of for a specific handle
    ///
    /// \param handle   FD/Socket whose events we're updating
    /// \param read     Whether we're interested in ready-to-read events
    /// \param write    Whether we're interested in ready-to-write events
    void update(platform::Handle handle, bool read, bool write);

    /// \brief  Remove a handle from the FDSET
    ///
    /// \param handle   Handle to remove
    void remove(platform::Handle handle);

    /// \brief  Poll for ready handles
    ///
    /// This actions blocks the thread (up to timeout) or until one of the registered FDs
    /// becomes ready
    ///
    /// \param fd_tracker   Tracker to update event status when one becomes ready
    /// \param timeout      How long to wait
    ///
    /// \return number of ready events
    size_t poll(FDTracker& fd_tracker, detail::GenericDuration timeout);

    private:
    logging::Logger logger_;
    std::map<platform::Handle, int> mirror_;
    platform::FileDescriptorSets sets_;
};


} // namespace backend
} // namespace mpspp
} // namespace foundation
} // namespace splitio

#endif // __SMPSPP_SELECT_WRAPPER_HPP
