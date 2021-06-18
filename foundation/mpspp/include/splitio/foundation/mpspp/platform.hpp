#ifndef SPLITIO_FOUNDATION_MPSPP_PLATFORM_HPP
#define SPLITIO_FOUNDATION_MPSPP_PLATFORM_HPP

#include <array>

#ifdef _WIN32
    #define NOMINMAX
    #include <winsock2.h>
    #undef NOMINMAX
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
    using P_SSIZE_T = int;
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
};
    
/// \brief  wrapper of the platform-specific errno function/macro
///
/// \return las error code occured in this thread
int ERRNO();

/// \brief  Create a pipe
///
/// \param handles  array of 2 platform-specific handles
///
/// \return 
int make_pipe(std::array<Handle, 2>& handles);

/// \brief  read from a pipe
///
/// \param fd       platform-specific handle
/// \param dummy    where to read to
/// \param length   how many bytes to read
///
/// \return 
P_SSIZE_T pipe_read(Handle fd, void *dummy, size_t length);

/// \brief  write to a pipe
///
/// \param fd   platform-specific handle
/// \param buf  data to be written
/// \param n    data length in bytes
///
/// \return 
P_SSIZE_T pipe_write(Handle fd, const void *buf, size_t n);

/// \brief  Configure a socket to work non-blocking
///
/// \param handle   Handle/Socket to configure
void set_non_blocking(splitio::foundation::mpspp::platform::Handle handle);

/// \brief  Close an fd/socket
///
/// \param handle   fd/socket to close
void socket_close(splitio::foundation::mpspp::platform::Handle handle);


} // namespace platform
} // namespace mpspp
} // namespace foundation
} // namespace splitio

#endif
