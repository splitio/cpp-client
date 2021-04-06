#ifndef MPSPP_PLATFORM_POSIX_HPP
#define MPSPP_PLATFORM_POSIX_HPP

#include <splitio/foundation/mpspp/plat_common.hpp>
#include <array>

#ifdef _WIN32
    #include <winsock2.h>
#else
    #include <sys/select.h>
    #include <sys/types.h>
#endif

namespace splitio {
namespace foundation {
namespace mpspp {
namespace platform {

#define FD_SET_READ  (1 << 0)
#define FD_SET_WRITE (1 << 1)

#ifdef _WIN32
    using Handle = SOCKET;
    using P_SSIZE_T = SSIZE_T;
#else
    using Handle = int;
    using P_SSIZE_T = ssize_t;
#endif


class FileDescriptorSets 
{
    public:
    FileDescriptorSets();
    int is_set(Handle handle);
    int select(int nfds, struct timeval *tv);
    void update(Handle handle, int old_mask, int new_mask);

    private:
    fd_set vec_ri_;
    fd_set vec_ro_;
    fd_set vec_wi_;
    fd_set vec_wo_;
#ifdef _WIN32
    fd_set vec_eo_;
#endif

    // TODO(mredolatti): add win32 with ifdef
};
    
int ERRNO();
int make_pipe(std::array<Handle, 2>& handles);
P_SSIZE_T pipe_read(Handle fd, void *dummy, size_t length);
P_SSIZE_T pipe_write(Handle fd, const void *buf, size_t n);

} // namespace platform
} // namespace mpspp
} // namespace foundation
} // namespace splitio

#endif
