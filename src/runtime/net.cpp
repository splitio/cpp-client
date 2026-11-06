#include "runtime/net.hpp"

#include <cstring>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace split::runtime {

namespace {

#ifdef _WIN32
using Socket = SOCKET;
constexpr Socket kInvalid = INVALID_SOCKET;
void CloseSocket(Socket s) { closesocket(s); }
// curl_global_init has already called WSAStartup by the time this runs.
#else
using Socket = int;
constexpr Socket kInvalid = -1;
void CloseSocket(Socket s) { close(s); }
#endif

}  // namespace

std::optional<std::string> OutboundIp() {
    const Socket s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s == kInvalid) return std::nullopt;
    sockaddr_in target{};
    target.sin_family = AF_INET;
    target.sin_port = htons(1);
    inet_pton(AF_INET, "10.255.255.255", &target.sin_addr);
    std::optional<std::string> out;
    if (connect(s, reinterpret_cast<const sockaddr*>(&target), sizeof(target)) == 0) {
        sockaddr_in local{};
        socklen_t len = sizeof(local);
        if (getsockname(s, reinterpret_cast<sockaddr*>(&local), &len) == 0) {
            char text[INET_ADDRSTRLEN] = {0};
            if (inet_ntop(AF_INET, &local.sin_addr, text, sizeof(text)) != nullptr) out = text;
        }
    }
    CloseSocket(s);
    return out;
}

}  // namespace split::runtime
