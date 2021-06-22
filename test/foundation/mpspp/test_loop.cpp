#include "splitio/foundation/coreutil/tguard.hpp"
#include "splitio/foundation/coreutil/scopeguard.hpp"
#include "splitio/foundation/logging/options.hpp"
#include "splitio/foundation/mpspp/platform.hpp"
#include <catch2/catch.hpp>

#include <chrono>
#include <splitio/foundation/mpspp/loop.hpp>
#include <splitio/foundation/logging/logging.hpp>
#include <thread>

#ifndef _WIN32
#include <arpa/inet.h> // bsd sockets constants (AF_*, SOCK_*, INADDR_*, etc)
#else
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h> 
#endif


TEST_CASE("MPSPP - loop - basic usage", "[MPSPP]")
{
    using splitio::foundation::coreutil::on_scope_exit;
    using splitio::foundation::coreutil::ThreadGuard;
    using splitio::foundation::coreutil::policies::JoinOnDestruct;
    using splitio::foundation::logging::Logger;
    using splitio::foundation::logging::LogLevel;
    using splitio::foundation::logging::Options;
    using splitio::foundation::mpspp::EventLoop;
    using splitio::foundation::mpspp::platform::set_non_blocking;
    using splitio::foundation::mpspp::platform::socket_close;
    Logger logger{Options{LogLevel::Info, ""}};
    EventLoop loop(logger);

    SECTION("waiting on an fd")
    {
        // Setup server socket, address & flags
        auto server_socket{socket(AF_INET, SOCK_DGRAM, 0)};
        REQUIRE(server_socket > 0);
        auto ss_cleanup{on_scope_exit([&server_socket]() { socket_close(server_socket); })};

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
        auto cs_cleanup{on_scope_exit([&client_socket]() { socket_close(client_socket); })};

        struct sockaddr_in destination_address;
        memset(&destination_address, 0, sizeof(destination_address));
        destination_address.sin_family = AF_INET;
        destination_address.sin_addr.s_addr = inet_addr("127.0.0.1");
        destination_address.sin_port = htons(9999);

        set_non_blocking(client_socket);

        // prepare a set of buffers for receiving and sending data.
        std::array<unsigned char, 1024> to_server; memset(to_server.data(), 0, 1024);
        std::array<unsigned char, 1024> to_client; memset(to_client.data(), 0, 1024);

        int executed{0};
        std::mutex exec_mtx;
        auto fd_handle{loop.setup_fd(server_socket, true, false, [&executed, &exec_mtx, &server_socket](bool read, bool write) {
            REQUIRE(read);
            REQUIRE(!write);

            // read so that select doesn't catch this event in the next iteration
            std::array<char, 10> dummy;
            auto received{recv(server_socket, dummy.data(), dummy.size(), 0)};
            REQUIRE(received == 5);
            {
                std::lock_guard<std::mutex> l{exec_mtx};
                executed++;
            }
        })};

        // start looping on a different thread
        ThreadGuard<JoinOnDestruct> loop_tread{&EventLoop::start, &loop};
        auto loop_cleanup{on_scope_exit([&loop]{ loop.stop(true); })};

        // send some bytes to the watched socket and check that the loop is awaken and the callback invoked.
        auto bytes_sent{sendto(client_socket, "hello", strlen("hello"), 0,
                reinterpret_cast<struct sockaddr *>(&destination_address), sizeof(destination_address))};
        REQUIRE(bytes_sent == 5);
        std::this_thread::sleep_for(std::chrono::milliseconds{100});
        {
            std::lock_guard<std::mutex> l{exec_mtx};
            REQUIRE(executed == 1);
        }

        // stop tracking the fd, write again and validate that the callback is no longer invoked.
        loop.submit([&fd_handle](EventLoop& l) { l.teardown_fd(std::move(fd_handle)); });
        bytes_sent = sendto(client_socket, "hello", strlen("hello"), 0,
                reinterpret_cast<struct sockaddr *>(&destination_address), sizeof(destination_address));
        REQUIRE(bytes_sent == 5);
        std::this_thread::sleep_for(std::chrono::milliseconds{100});
        {
            std::lock_guard<std::mutex> l{exec_mtx};
            REQUIRE(executed == 1);
        }
    }

    SECTION("waiting on timers")
    {
        int expirations_a{0};
        int expirations_b{0};
        int expirations_c{0};
        std::mutex exp_mutex;

        auto t1_handle{loop.setup_timer(std::chrono::milliseconds{1000}, [&expirations_a, &exp_mutex]() {
            std::lock_guard<std::mutex> l{exp_mutex};
            expirations_a++;
        })};

        auto t2_handle{loop.setup_timer(std::chrono::milliseconds{1500}, [&expirations_b, &exp_mutex]() {
            std::lock_guard<std::mutex> l{exp_mutex};
            expirations_b++;
        })};

        auto t3_handle{loop.setup_timer(std::chrono::milliseconds{2000}, [&expirations_c, &exp_mutex]() {
            std::lock_guard<std::mutex> l{exp_mutex};
            expirations_c++;
        })};

        // start looping on a different thread
        ThreadGuard<JoinOnDestruct> loop_tread{&EventLoop::start, &loop};
        auto loop_cleanup{on_scope_exit([&loop]{ loop.stop(true); })};

        // wait until the first timer is done
        std::this_thread::sleep_for(std::chrono::milliseconds{1250});
        {
            std::lock_guard<std::mutex> l{exp_mutex};
            REQUIRE(expirations_a == 1);
            REQUIRE(expirations_b == 0);
            REQUIRE(expirations_c == 0);
        }

        // wait until the third timer is done
        std::this_thread::sleep_for(std::chrono::milliseconds{500});
        {
            std::lock_guard<std::mutex> l{exp_mutex};
            REQUIRE(expirations_a == 1);
            REQUIRE(expirations_b == 1);
            REQUIRE(expirations_c == 0);
        }

        // cancel the third one and wait (to validate that it never triggered)
        loop.submit([&t3_handle](EventLoop& l) { l.teardown_timer(std::move(t3_handle)); });
        std::this_thread::sleep_for(std::chrono::milliseconds{500});
        {
            std::lock_guard<std::mutex> l{exp_mutex};
            REQUIRE(expirations_a == 1);
            REQUIRE(expirations_b == 1);
            REQUIRE(expirations_c == 0);
        }
    }

    SECTION("repeatable timers")
    {
        int expirations{0};
        std::mutex exp_mutex;

        auto handle{loop.setup_timer(std::chrono::milliseconds{200}, [&expirations, &exp_mutex]() {
            std::lock_guard<std::mutex> l{exp_mutex};
            expirations++;
        }, true)};

        ThreadGuard<JoinOnDestruct> loop_tread{&EventLoop::start, &loop};
        auto loop_cleanup{on_scope_exit([&loop]{ loop.stop(true); })};

        // wait until the first timer is done
        std::this_thread::sleep_for(std::chrono::milliseconds{1100});
        {
            std::lock_guard<std::mutex> l{exp_mutex};
            REQUIRE(expirations == 5);
        }
    }
}

