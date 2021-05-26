#ifndef SPLITIO_TEST_UTIL_SERVER_HPP
#define SPLITIO_TEST_UTIL_SERVER_HPP

#include <string>
#include <functional>
#include <thread>
#include <mutex>
#include <memory>
#include <array>

#ifndef _WIN32
#include <sys/socket.h>
#include <netinet/tcp.h>
#include <netdb.h>
#include <unistd.h>

namespace splitio {
namespace test {
namespace util {
namespace platform {
    using socket_t = int;
    using option_t = int;
    const auto ShutWr{SHUT_WR};
    const auto ShutRd{SHUT_RD};
} // namespace detail
} // namespace util
} // namespace test
} // namespace splitio
#else
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h> 

namespace splitio {
namespace test {
namespace util {
namespace platform {
    using socket_t = SOCKET;
    using option_t = const char;
    const auto ShutWr{SD_SEND};
    const auto ShutRd{SD_RECEIVE};
} // namespace detail
} // namespace util
} // namespace test
} // namespace splitio
#endif


#include <splitio/foundation/http/request.hpp>
#include <splitio/foundation/http/response.hpp>
#include <splitio/foundation/coreutil/expected.hpp>


namespace splitio {
namespace test {
namespace util {

namespace detail {

class Connection
{
    public:
    using buffer_t = std::array<char, 1024 * 512>;
    using buffer_pointer_t = std::unique_ptr<buffer_t>;

    explicit Connection(platform::socket_t fd);
    buffer_pointer_t read();
    void write(const std::string& data);
    void finish();

    private:
    platform::socket_t fd_;
};

class ConnectionAcceptor
{
    public:
    enum class Error {
        Aborted,
        Broken
    };

    using ExpectedConnection = foundation::coreutil::Expected<Connection, Error>;
    using AcceptError = foundation::coreutil::Unexpected<Error>;

    explicit ConnectionAcceptor();
    ~ConnectionAcceptor() = default;

    ExpectedConnection accept();
    void shutdown();
    int64_t port() const;


    private:
    int64_t port_{12345};
    platform::socket_t listener_fd_;
};

class RequestParser
{
    enum class Error
    {
        MethodEndNotFound,
        Something
    };

    public:
    using Result = foundation::coreutil::Expected<foundation::http::Request, Error>;
    using InvalidResult = foundation::coreutil::Unexpected<Error>;
    static Result parse(Connection::buffer_pointer_t raw);
};

class Router
{
    public:
    using StatelessHandler = std::function<foundation::http::Response(foundation::http::Request)>;
    using StreamingHandler = std::function<void(foundation::http::Request)>;
    void map(foundation::http::Request::Verb verb, const std::string& path, StatelessHandler handler);
    void handle(foundation::http::Request&&, Connection conn);

    private:
    using key_t = std::pair<foundation::http::Request::Verb, std::string>;
    std::map<key_t, StatelessHandler> mapper_;
};

} // namespace detail

class StatelessHttpServer
{
    public:
    explicit StatelessHttpServer() = default;
    ~StatelessHttpServer() = default;
    StatelessHttpServer(const StatelessHttpServer&) = delete;
    StatelessHttpServer(StatelessHttpServer&&) = delete;
    StatelessHttpServer& operator=(const StatelessHttpServer&) = delete;
    StatelessHttpServer& operator=(StatelessHttpServer&&) = delete;

    StatelessHttpServer& when(foundation::http::Request::Verb verb, const std::string& path, detail::Router::StatelessHandler&& handler);
    int64_t port() const;
    void start();
    void stop();

    private:
    detail::ConnectionAcceptor acceptor_;
    detail::Router router_;
    mutable std::mutex req_handlers_guard_;
    std::map<std::thread::id, std::thread> request_handler_threads_;
};

} // namespace util
} // namespace test
} // namespace splitio

#endif
