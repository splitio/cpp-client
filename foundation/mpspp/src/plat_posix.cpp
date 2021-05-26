#include <splitio/foundation/mpspp/platform.hpp>

#include <cstring>
#include <cerrno>
#include <unistd.h>
#include <fcntl.h>

namespace splitio {
namespace foundation {
namespace mpspp {
namespace platform {

FileDescriptorSets::FileDescriptorSets()
{
    FD_ZERO(&vec_ri_);
    FD_ZERO(&vec_wi_);
}

int FileDescriptorSets::is_set(int handle)
{
    return  (FD_ISSET(handle, &vec_ro_) ? FD_SET_READ : 0)  |
            (FD_ISSET(handle, &vec_wo_) ? FD_SET_WRITE : 0);
}

int FileDescriptorSets::select(int nfds, struct timeval *tv)
{
    memcpy(&vec_ro_, &vec_ri_, sizeof(fd_set));
    memcpy(&vec_wo_, &vec_wi_, sizeof(fd_set));
    return ::select(nfds, &vec_ro_, &vec_wo_, nullptr, tv);
}

void FileDescriptorSets::update(int handle, int, int new_mask) // old mask unused
{
    if (new_mask & FD_SET_READ) {
        FD_SET (handle, &vec_ri_);
    } else {
        FD_CLR (handle, &vec_ri_);
    }

    if (new_mask & FD_SET_WRITE) {
        FD_SET (handle, &vec_wi_);
    } else {
        FD_CLR (handle, &vec_wi_);
    }
}

int ERRNO()
{
    return errno;
}

int make_pipe(std::array<Handle, 2>& handles)
{
    auto ret{pipe(handles.data())};
    fcntl(handles[0], F_SETFD, FD_CLOEXEC);
    fcntl(handles[0], F_SETFL, O_NONBLOCK);
    fcntl(handles[1], F_SETFD, FD_CLOEXEC);
    fcntl(handles[1], F_SETFL, O_NONBLOCK);
    return ret;
}

P_SSIZE_T pipe_read(Handle fd, void *dummy, size_t length)
{
    return read(fd, dummy, length);
}

P_SSIZE_T pipe_write(Handle fd, const void *buf, size_t) // n unused
{
    return write(fd, buf, 1);
}

void set_non_blocking(splitio::foundation::mpspp::platform::Handle handle)
{
    auto flags{fcntl(handle, F_GETFL, 0)};
    fcntl(handle, flags | O_NONBLOCK);
}

void socket_close(splitio::foundation::mpspp::platform::Handle handle)
{
    close(handle);
}


} // namespace platform
} // namespace mpspp
} // namespace foundation
} // namespace splitio
