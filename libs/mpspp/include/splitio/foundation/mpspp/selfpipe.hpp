#ifndef MPSPP_SELF_PIPE
#define MPSPP_SELF_PIPE

#include <array>
#include <splitio/foundation/mpspp/platform.hpp>

namespace splitio {
namespace foundation {
namespace mpspp {
namespace internal {

class SelfPipe
{
    public:
        SelfPipe();
        ~SelfPipe() = default; // TODO(mredolatti): Review this
        SelfPipe(const SelfPipe&) = delete;
        SelfPipe(SelfPipe&&) = delete;
        SelfPipe& operator=(const SelfPipe&) = delete;
        SelfPipe&& operator=(SelfPipe&&) = delete;

        platform::Handle read_handle() const;
        void trigger();
        void ack();

    private:
        std::array<platform::Handle, 2> fds_;
};

} // namespace internal
} // namespace mpspp
} // namespace foundation
} // namespace splitio

#endif // MPSPP_SELF_PIPE

