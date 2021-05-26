#include <splitio/foundation/mpspp/platform.hpp>
#include <iostream>

namespace splitio {
namespace foundation {
namespace mpspp {
namespace platform {

class WSAInitializer
{
    public:
    WSAInitializer()
    {
        WSADATA wsaData;
        if (WSAStartup(0x202, &wsaData) != 0) {
            // TODO(mredolatti): ?
            std::cerr << "WSA STARTUP FAILED\n";
            std::abort();
        }
    }
    WSAInitializer(const WSAInitializer&) = delete;
    WSAInitializer(WSAInitializer&&) = delete;
    WSAInitializer& operator=(const WSAInitializer&) = delete;
    WSAInitializer& operator=(WSAInitializer&&) = delete;
    ~WSAInitializer()
    {
        WSACleanup();
    }
};

static WSAInitializer _wsaInit;

FileDescriptorSets::FileDescriptorSets()
{
    FD_ZERO(&vec_ri_);
    FD_ZERO(&vec_wi_);
    FD_ZERO(&vec_eo_);
}

int FileDescriptorSets::is_set(Handle handle)
{
    return  (FD_ISSET(handle, &vec_ro_) ? FD_SET_READ : 0)  |
            (FD_ISSET(handle, &vec_wo_) ? FD_SET_WRITE : 0) |
            // In some rare scenarios writes can be signaled thru the exception fd_set in windows
            // (mother of shrugs)
            (FD_ISSET(handle, &vec_eo_) ? FD_SET_WRITE : 0);
}

void FileDescriptorSets::update(Handle handle, int old_mask, int new_mask)
{
    if ((old_mask ^ new_mask) & FD_SET_READ) {
        if (new_mask & FD_SET_READ) {
            FD_SET (handle, &vec_ri_);
        } else {
            FD_CLR (handle, &vec_ri_);
        }
    }

    if ((old_mask ^ new_mask) & FD_SET_WRITE) {
        if (new_mask & FD_SET_WRITE) {
            FD_SET (handle, &vec_wi_);
        } else {
            FD_CLR (handle, &vec_wi_);
        }
    }
}

int FileDescriptorSets::select(int nfds, struct timeval *tv)
{
    memcpy(&vec_ro_, &vec_ri_, sizeof(fd_set));
    memcpy(&vec_wo_, &vec_wi_, sizeof(fd_set));
    memcpy(&vec_eo_, &vec_wi_, sizeof(fd_set));
    return ::select(nfds, &vec_ro_, &vec_wo_, &vec_eo_, tv);
}

int ERRNO()
{
    auto err{WSAGetLastError()};
    /* on windows, select returns incompatible error codes, fix this */
    if (err >= WSABASEERR && err < WSABASEERR + 1000) {
        if (err == WSAENOTSOCK) {
            err = EBADF;
        } else {
            err -= WSABASEERR;
        }
    }
    return err;
}


int make_pipe(std::array<Handle, 2>& handles)
{
    // Setup a TCP socket, bind it to a loopback address and start listening for connections
    SOCKET listener;
    if ((listener = socket(AF_INET, SOCK_STREAM, 0)) == INVALID_SOCKET)
        return -1;
    struct sockaddr_in addr{0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    int addr_size{sizeof(addr)};
    if (bind(listener, (struct sockaddr *)&addr, addr_size))
        goto fail;
    if (getsockname(listener, (struct sockaddr *)&addr, &addr_size))
        goto fail;
    if (listen(listener, 1))
        goto fail;
 
    // Create a socket and connect to the listener one
    SOCKET connector{socket(AF_INET, SOCK_STREAM, 0)};
    if (connector == INVALID_SOCKET)
        goto fail;
    if (connect(connector, (struct sockaddr *) &addr, addr_size))
        goto fail;
  
    // Create a socket and use it to accept the incoming connection at the listener
    SOCKET acceptor;
    if ((acceptor = accept(listener, 0, 0)) == INVALID_SOCKET)
        goto fail;
  
    /* windows vista returns fantasy port numbers for sockets:
     * example for two interconnected tcp sockets:
     *
     * (Socket::unpack_sockaddr_in getsockname $sock0)[0] == 53364
     * (Socket::unpack_sockaddr_in getpeername $sock0)[0] == 53363
     * (Socket::unpack_sockaddr_in getsockname $sock1)[0] == 53363
     * (Socket::unpack_sockaddr_in getpeername $sock1)[0] == 53365
     *
     * wow! tridirectional sockets!
     *
     * this way of checking ports seems to work:
     */
    if (getpeername(connector, (struct sockaddr *)&addr, &addr_size))
        goto fail;
  
    struct sockaddr_in adr2;
    int adr2_size{sizeof(adr2)};
    if (getsockname(acceptor, (struct sockaddr *)&adr2, &adr2_size))
        goto fail;
  
    errno = WSAEINVAL;
    if (addr_size != adr2_size
        || addr.sin_addr.s_addr != adr2.sin_addr.s_addr /* just to be sure, I mean, it's windows */
        || addr.sin_port        != adr2.sin_port)
        goto fail;
 
    // We no longer need the listener socket, since we now have a pair of sockets ready for polling and writing
    closesocket (listener);
 
    // make the socket non-blocking
    auto arg{static_cast<unsigned long>(1)};
    ioctlsocket(connector, FIONBIO, &arg);
    ioctlsocket(acceptor, FIONBIO, &arg);

    // get file descriptors associated to windows socket handles
    handles[0] = connector;
    handles[1] = acceptor;
    return 0;
  
    fail:
    closesocket (listener);
    if (connector != INVALID_SOCKET) closesocket (connector);
    if (acceptor != INVALID_SOCKET) closesocket (acceptor);
    return -1;
}

P_SSIZE_T pipe_read(Handle handle, void *data, size_t length)
{
    WSABUF buf;
    DWORD recvd;
    DWORD flags = 0;
    buf.buf = (char *) data;
    buf.len = length;
    auto res{ WSARecv(handle, &buf, 1, &recvd, &flags, 0, 0) };
    return (res == 0) ? recvd : res;
}

P_SSIZE_T pipe_write(Handle handle, const void* data, size_t length)
{
    WSABUF buf;
    DWORD sent;
    buf.buf = (char *)data;
    buf.len = length;
    return WSASend (handle, &buf, 1, &sent, 0, 0, 0);
}

void set_non_blocking(splitio::foundation::mpspp::platform::Handle handle)
{
    // make the socket non-blocking
    auto arg{static_cast<unsigned long>(1)};
    ioctlsocket(handle, FIONBIO, &arg);
    ioctlsocket(handle, FIONBIO, &arg);
}

void socket_close(splitio::foundation::mpspp::platform::Handle handle)
{
    closesocket(handle);
}

} // namespace platform
} // namespace mpspp
} // namespace foundation
} // namespace splitio
