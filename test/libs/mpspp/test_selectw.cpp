#include "splitio/foundation/logging/logging.hpp"
#include "splitio/foundation/logging/options.hpp"
#include "splitio/foundation/mpspp/platform.hpp"
#include <catch2/catch.hpp>

#include <chrono>
#include <iostream>
#include <splitio/foundation/mpspp/selectw.hpp>
#include <splitio/foundation/mpspp/fdtracker.hpp>
#include <splitio/foundation/logging/logging.hpp>

#ifndef _WIN32

#include <sys/socket.h>
#include <netinet/tcp.h>
#include <netdb.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <fcntl.h>

void set_non_blocking(splitio::foundation::mpspp::platform::Handle handle)
{
    auto flags{fcntl(handle, F_GETFL, 0)};
    fcntl(handle, flags | O_NONBLOCK);
}

void socket_close(splitio::foundation::mpspp::platform::Handle handle)
{
    close(handle);
}
#else
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h> 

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
#endif // _WIN32

TEST_CASE("MPSPP - select() wrapper", "[MPSPP]")
{
    using splitio::foundation::mpspp::backend::SelectWrapper;
    using splitio::foundation::mpspp::FDTracker;
    using splitio::foundation::logging::Logger;
    using splitio::foundation::logging::Options;

    Logger logger{Options{}};
    SelectWrapper sw{logger};
    FDTracker fdt{logger};

    // Setup server socket, address & flags
    auto server_socket{socket(AF_INET, SOCK_DGRAM, 0)};
    REQUIRE(server_socket > 0);

    struct sockaddr_in server_address;
    memset(&server_address, 0, sizeof(server_address));
    server_address.sin_family = AF_INET;
    server_address.sin_addr.s_addr = INADDR_ANY;
    server_address.sin_port = htons(9999);
    auto bres{bind(server_socket, reinterpret_cast<struct sockaddr*>(&server_address), sizeof(server_address))};
    REQUIRE(bres == 0);

    set_non_blocking(server_socket);

    // Setup client socket, address & flags
    auto client_socket{socket(AF_INET, SOCK_DGRAM, 0)};
    REQUIRE(client_socket > 0);

    struct sockaddr_in destination_address;
    memset(&destination_address, 0, sizeof(destination_address));
    destination_address.sin_family = AF_INET;
    destination_address.sin_addr.s_addr = inet_addr("127.0.0.1");
    destination_address.sin_port = htons(9999);

    set_non_blocking(client_socket);

    // prepare a set of buffers for receiving and sending data.
    std::array<unsigned char, 1024> to_server; memset(to_server.data(), 0, 1024);
    std::array<unsigned char, 1024> to_client; memset(to_client.data(), 0, 1024);

    // Test sections

    SECTION("fd not registered should not awake select on call") {
        int server_reads{0};
        int server_writes{0};
        fdt.track(server_socket, [&server_reads, &server_writes](bool read, bool write) {
            if (read) server_reads++;
            if (write) server_writes++;
        });
        sw.update(server_socket, false, false);

        auto bytes_sent{sendto(client_socket, "hello", strlen("hello"), 0,
                reinterpret_cast<struct sockaddr *>(&destination_address), sizeof(destination_address))};
        REQUIRE(bytes_sent == 5);

        auto events{sw.poll(fdt, std::chrono::milliseconds{100})};
        REQUIRE(events == 0);
        REQUIRE(!fdt.has_pending());
    }

    SECTION("fd registered for read should be awaken the select call") {
        int server_reads{0};
        int server_writes{0};
        fdt.track(server_socket, [&server_reads, &server_writes](bool read, bool write) {
            if (read) server_reads++;
            if (write) server_writes++;
        });
        sw.update(server_socket, true, false);

        // poll once
        auto events{sw.poll(fdt, std::chrono::milliseconds{100})};
        REQUIRE(events == 0);
        REQUIRE(!fdt.has_pending());
        REQUIRE(server_reads == 0);
        REQUIRE(server_writes == 0);

        auto bytes_sent{sendto(client_socket, "hello", strlen("hello"), 0,
                reinterpret_cast<struct sockaddr *>(&destination_address), sizeof(destination_address))};
        REQUIRE(bytes_sent == 5);

        // poll again, after writing
        events = sw.poll(fdt, std::chrono::milliseconds{100});
        REQUIRE(events == 1);
        REQUIRE(fdt.has_pending());
        auto popped = fdt.pop_pending();
        popped->invoke_handler();
        REQUIRE(server_reads == 1);
        REQUIRE(server_writes == 0);

        // poll again, should not have changed
        events = sw.poll(fdt, std::chrono::milliseconds{100});
        REQUIRE(events == 1);
        REQUIRE(fdt.has_pending());
        popped = fdt.pop_pending();
        popped->invoke_handler();
        REQUIRE(server_reads == 2);
        REQUIRE(server_writes == 0);

        // read and then poll again, everything should be 0
        std::array<char, 10> dummy;
        auto received{recv(server_socket, dummy.data(), dummy.size(), 0)};
#ifdef _WIN32
        if (received == SOCKET_ERROR) {
            std::cout << "LAST ERROR:" << WSAGetLastError() << '\n';
        }
#endif
        REQUIRE(received == 5);

        events = sw.poll(fdt, std::chrono::milliseconds{100});
        REQUIRE(events == 0);
        REQUIRE(!fdt.has_pending());

    }

    SECTION("select not awakened after fd removed") {
        int server_reads{0};
        int server_writes{0};
        fdt.track(server_socket, [&server_reads, &server_writes](bool read, bool write) {
            if (read) server_reads++;
            if (write) server_writes++;
        });
        sw.update(server_socket, true, false);

        // poll once
        auto events{sw.poll(fdt, std::chrono::milliseconds{100})};
        REQUIRE(events == 0);
        REQUIRE(!fdt.has_pending());
        REQUIRE(server_reads == 0);
        REQUIRE(server_writes == 0);

        auto bytes_sent{sendto(client_socket, "hello", strlen("hello"), 0,
                reinterpret_cast<struct sockaddr *>(&destination_address), sizeof(destination_address))};
        REQUIRE(bytes_sent == 5);

        // poll again, after writing
        events = sw.poll(fdt, std::chrono::milliseconds{100});
        REQUIRE(events == 1);
        REQUIRE(fdt.has_pending());
        auto popped = fdt.pop_pending();
        popped->invoke_handler();
        REQUIRE(server_reads == 1);
        REQUIRE(server_writes == 0);

        // read and then poll again, everything should be 0
        std::array<char, 10> dummy;
        auto received{recv(server_socket, dummy.data(), dummy.size(), 0)};
        REQUIRE(received == 5);

        events = sw.poll(fdt, std::chrono::milliseconds{100});
        REQUIRE(events == 0);
        REQUIRE(!fdt.has_pending());

        // write again
        bytes_sent = sendto(client_socket, "hello", strlen("hello"), 0,
                reinterpret_cast<struct sockaddr *>(&destination_address), sizeof(destination_address));
        REQUIRE(bytes_sent == 5);

        // Remove the socket and poll again.
        sw.remove(server_socket);
        events = sw.poll(fdt, std::chrono::milliseconds{100});
        REQUIRE(events == 0);
        REQUIRE(!fdt.has_pending());
        REQUIRE(server_reads == 1);
        REQUIRE(server_writes == 0);
    }

    socket_close(server_socket);
    socket_close(client_socket);
}

