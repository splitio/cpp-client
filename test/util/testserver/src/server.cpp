#include "splitio/foundation/http/headers.hpp"
#include <splitio/test/util/server.hpp>

#include <thread>
#include <sstream>
#include <iostream>
#include <cstring>

#include <splitio/foundation/backports/memory.hpp>
#include <splitio/foundation/backports/string_view.hpp>
#include <splitio/foundation/http/request.hpp>

namespace splitio {
namespace test {
namespace util {

namespace platform {
#ifndef _WIN32
static auto close_socket{&close};
#else
static auto close_socket{&closesocket};
#endif
}// namespace platform

using foundation::backports::string_view;

namespace detail {

// WSA Initializer in case we're in windows
#ifdef _WIN32
namespace win32 {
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
} // namespace win32
#endif

// Connection Acceptor

ConnectionAcceptor::ConnectionAcceptor()
{
    struct addrinfo hints;
    memset (&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;

    struct addrinfo* res;
    std::string port_str{std::to_string(0)};
    if (::getaddrinfo(nullptr, port_str.c_str(), &hints, &res) != 0) {
        perror ("getaddrinfo() error");
        exit(1);
    }

    // socket and bind
    struct addrinfo* p;
    for (p = res; p!=nullptr; p=p->ai_next) {
        listener_fd_= socket(p->ai_family, p->ai_socktype, 0);
        platform::option_t option{1};
        setsockopt(listener_fd_, SOL_SOCKET, SO_REUSEADDR, &option, sizeof(option));
        if (listener_fd_== -1) {
            continue;
        }

        if (bind(listener_fd_, p->ai_addr, p->ai_addrlen) == 0) {
            break;
        }
    }

    if (p == nullptr) {
        perror ("socket() or bind()");
        exit(1);
    }
    freeaddrinfo(res);

    if (listen(listener_fd_, 1000000) != 0) {
        perror("listen() error");
        exit(1);
    }

    // Retrieve port and store it:
    struct sockaddr bound_address;
    socklen_t addrlen{sizeof(bound_address)};
    if (getsockname(listener_fd_, &bound_address, &addrlen)) {
        perror("getsockname() error");
        exit(1);
    }

    if (bound_address.sa_family != AF_INET) {
        perror("retrieved address is of incorrect family.");
        exit(1);
    }

    const auto* as_inet_addr{reinterpret_cast<sockaddr_in*>(&bound_address)};
    port_ = ntohs(as_inet_addr->sin_port);
}  

ConnectionAcceptor::ExpectedConnection ConnectionAcceptor::accept()  // NOLINT(readability-make-member-function-const)
{
    struct sockaddr_in clientaddr;
    auto addrlen{static_cast<socklen_t>(sizeof(clientaddr))};
    auto conn_fd{::accept(this->listener_fd_, reinterpret_cast<struct sockaddr *>(&clientaddr), &addrlen)};
    if (conn_fd < 0) {
        std::cerr << "error in accept(). Res: " << conn_fd << " error: " << errno << '\n';
        if (errno == ECONNABORTED) {
            return ConnectionAcceptor::AcceptError{ConnectionAcceptor::Error::Aborted};
        }
        return ConnectionAcceptor::AcceptError{ConnectionAcceptor::Error::Broken};
    }

    platform::option_t option{1};
    auto res{setsockopt(conn_fd, IPPROTO_TCP, TCP_NODELAY, &option, sizeof(option))};
    std::cout << "sockopt: " << res << '\n';

    return Connection{conn_fd};
}

int64_t ConnectionAcceptor::port() const
{
    return port_;
}

void ConnectionAcceptor::shutdown() // NOLINT(readability-make-member-function-const)
{
    ::shutdown(listener_fd_, platform::ShutRd);
    platform::close_socket(listener_fd_);
}


// Connection:

Connection::Connection(platform::socket_t fd) :
    fd_{fd}
{}

Connection::buffer_pointer_t Connection::read() // NOLINT
{
    Connection::buffer_pointer_t buf_ptr{foundation::backports::make_unique<Connection::buffer_t>()};
    auto received{recv(fd_, buf_ptr->data(), buf_ptr->max_size(), 0)};
    if (received < 0) { // receive error
        std::cout << "error when receiving: " << received << '\n';
        // handle
        exit(5);
    } else if (received == 0) { // connection ended
        return Connection::buffer_pointer_t{};
    } else {
        buf_ptr->data()[received] = '\0';
        return buf_ptr;
    }
}

void Connection::write(const std::string& data) // NOLINT
{
    auto result{::send(fd_, data.data(), data.size(), 0)};
    std::cout << "write result: " << result << '\n';
}

void Connection::finish() //NOLINT
{
    auto res{shutdown(fd_, platform::ShutWr)};
    if (res) {
        std::cout << "error shutting down FD " << fd_ << " for writing\n";
    }
    res = platform::close_socket(fd_);
    std::cout  << "close result: " << res << '\n';
}

// Router

void Router::map(foundation::http::Request::Verb verb, const std::string& path, StatelessHandler handler)
{
    mapper_.emplace(std::make_pair(verb, path), std::move(handler));
}

void Router::handle(foundation::http::Request&& request, Connection conn)
{
    auto it{mapper_.find(std::make_pair(request.verb(), request.url()))};
    if (it == mapper_.end()) {
        conn.write("HTTP/1.1 404 Not Found\r\n");
        conn.finish();
        return;
    }

    auto response{it->second(request)};

    std::stringstream response_txt;
    response_txt    << response.status_line().protocol() << " "
                    << response.status_line().status() << " "
                    << response.status_line().reason() << "\r\n";

    for (const auto& header: response.headers()) {
        response_txt << header.first << ": " << header.second << "\r\n";
    }

    if (!response.body().empty()) {
        response_txt << "Content-Length: " << response.body().size() << "\r\n";
    }

    response_txt << "\r\n";
    response_txt << response.body();

    conn.write(response_txt.str());
    conn.finish();
}

// RequestParser

RequestParser::Result RequestParser::parse(Connection::buffer_pointer_t raw)
{
    /*
    auto view{string_view{raw->data()}};

    auto method_end{view.find_first_of(" \t\r\n")};
    if (method_end == -1) return InvalidResult{detail::RequestParser::Error::MethodEndNotFound};

    auto path_end{view.find_first_of(" \t", method_end + 1)};
    if (path_end  == -1) return InvalidResult{detail::RequestParser::Error::MethodEndNotFound};

    auto protocol_end{view.find_first_of(" \t\r\n", path_end + 1)};
    if (protocol_end  == -1) return InvalidResult{detail::RequestParser::Error::MethodEndNotFound};

//    auto url_end{url_start.find_first_of(" \t")};
//    auto protocol_start{url_start.substr(url_end)};
//    auto protocol_end{protocol_start.find_first_of(" \t\r\n")};

    std::cout << "Method: "     << view.substr(0, method_end) << '\n';
    std::cout << "URL: "        << view.substr(method_end + 1, path_end) << '\n';
    std::cout << "Protocol: "   << view.substr(path_end + 1, protocol_end) << '\n';
*/

    auto* buffer{raw->data()};
    const auto* method{std::strtok(buffer, " \t\r\n")};
    const auto* path{strtok(nullptr, " \t")};
    const auto* protocol{strtok(nullptr, " \t\r\n")};

    std::cout << "Method: " << method << '\n'; 
    std::cout << "Path: " << path << '\n';
    std::cout << "Protocol: " << protocol << '\n' ;

    foundation::http::Headers headers;
    while (true) {
        const auto* key{strtok(nullptr, "\r\n: \t")};
        if (!key) {
            break;
        }

        const auto* value{strtok(nullptr, "\r\n")};
        while(*value == ' ') {
            value++;
        }

        headers.set(key, value);

        const auto *next{value + std::strlen(value) + 1};
        if (*(next+1) == '\r' && *(next+2) == '\n') {
            break;
        }
    }

    return foundation::http::Request::Builder()
        .with_verb(foundation::http::Request::Verb::Get)
        .with_url(path)
        .with_headers(headers)
        .build();

/*
    if (qs = strchr(uri, '?'))
    {
        *qs++ = '\0'; //split URI
    } else {
        qs = uri - 1; //use an empty string
    }
*/
/*
    t++; // now the *t shall be the beginning of user payload
    t2 = request_header("Content-Length"); // and the related header if there is  
    payload = t;
    payload_size = t2 ? atol(t2) : (rcvd-(t-buf));
*/
    return RequestParser::InvalidResult{RequestParser::Error::Something};
}


} // namespace detail

StatelessHttpServer& StatelessHttpServer::when(foundation::http::Request::Verb verb, const std::string& path, detail::Router::StatelessHandler&& handler)
{
    router_.map(verb, path, std::move(handler));
    return *this;
}

int64_t StatelessHttpServer::port() const
{
    return acceptor_.port();
}

void StatelessHttpServer::start()
{
    while (true) {

        // Accept an incoming connection
        auto maybe_conn{acceptor_.accept()};
        if (!maybe_conn.has_result()) {
            return;
        }

        auto& conn{maybe_conn.result()};

        // Create a new thread that will handle the connection.
        std::thread t = std::thread([this, &conn]() {
            detail::RequestParser::parse(conn.read()).on_success([this, conn](foundation::http::Request&& r) {
                router_.handle(std::move(r), conn);
            });

            // Once the request has been properly handled, thread termination is inminent.
            // Detach it so that the object can be safely destroyed, and remove it from the active
            // threads map.
            const auto this_thread_id{std::this_thread::get_id()};
            {
                std::lock_guard<std::mutex> lock{req_handlers_guard_};
                const auto it{request_handler_threads_.find(this_thread_id)};
                if (it != request_handler_threads_.end()) {
                    it->second.detach();
                }
                request_handler_threads_.erase(this_thread_id);
            }
        });

        // Keep track of the thread so it can be stopped when the server is stopped/destroyed
        {
            std::lock_guard<std::mutex> lock{req_handlers_guard_};
            auto tid{t.get_id()};
            request_handler_threads_[tid] =  std::move(t);
        }
    }
}

void StatelessHttpServer::stop()
{
    acceptor_.shutdown();
}

} // namespace util
} // namespace test
} // namespace splitio
