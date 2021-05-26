#ifndef __SMPSPP_SELECT_WRAPPER_HPP
#define __SMPSPP_SELECT_WRAPPER_HPP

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

    explicit SelectWrapper(logging::Logger logger);
    SelectWrapper(const SelectWrapper&) = delete;
    SelectWrapper(SelectWrapper&&) = default;
    SelectWrapper& operator=(const SelectWrapper&) = delete;
    SelectWrapper& operator=(SelectWrapper&&) = default;
    ~SelectWrapper() = default; // TODO(mredolatti): check this!

    void update(platform::Handle handle, bool read, bool write);
    void remove(platform::Handle handle);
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
