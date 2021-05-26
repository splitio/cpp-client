#include <splitio/foundation/mpspp/selfpipe.hpp>

#include <iostream>
#include <array>

#include <splitio/foundation/mpspp/platform.hpp>

namespace splitio {
namespace foundation {
namespace mpspp {
namespace internal{ 

SelfPipe::SelfPipe() 
{
    auto attempts{1024};
    while (--attempts && platform::make_pipe(fds_));
    if (attempts == 0) {
        // TODO(mredolatti): ?
        std::cout << "FATAL: Pipe creation failed.\n";
        std::abort();
    }
}

SelfPipe::~SelfPipe()
{
    platform::socket_close(fds_[0]);
    platform::socket_close(fds_[1]);
}


platform::Handle SelfPipe::read_handle() const
{
    return fds_[0];
}

void SelfPipe::trigger()
{
    platform::pipe_write(fds_[1], &(fds_[1]), 1);
}

void SelfPipe::ack() //// NOLINT(readability-make-member-function-const)
{
    std::array<char, 4> dummy;
    while (true) {
        auto res{platform::pipe_read(read_handle(), dummy.data(), dummy.size())};
#ifdef _WIN32
        if (res == SOCKET_ERROR) {
            auto err{ WSAGetLastError() };
            // windows way of signaling that no more data is available
            if (err == WSAEWOULDBLOCK) {
                break;
            }
        }
#endif
        if (res >= 0 && res < dummy.size()) {
            // we're done
            break;
        }
        if (res < 0) {
            // TODO(mredolatti): Handle error! maybe propagate it?
            break;
        }
    }
}

} // namespace internal
} // namespace mpspp
} // namespace foundation
} // namespace splitio

