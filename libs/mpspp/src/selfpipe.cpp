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
    auto res{platform::pipe_read(read_handle(), dummy.data(), dummy.size())};
    // TODO(mredolatti): ?
//    if (res == SOCKET_ERROR) {
//        std::cout << "error en el read: " << WSAGetLastError() << '\n';
//    }
}

} // namespace internal
} // namespace mpspp
} // namespace foundation
} // namespace splitio

