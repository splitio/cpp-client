#include "mock_server.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <cctype>
#include <chrono>
#include <cstdlib>
#include <stdexcept>
#include <system_error>

namespace split_test {

namespace {

#ifdef _WIN32
using Socket = SOCKET;
using AddrLen = int;
const Socket kInvalid = INVALID_SOCKET;
struct Winsock {
    Winsock() {
        WSADATA data;
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) throw std::runtime_error("mock server: WSAStartup failed");
    }
    ~Winsock() { WSACleanup(); }
};
void StartSockets() { static const Winsock winsock; }
// A graceful close: the response is delivered before the connection ends.
void CloseSocket(Socket s) {
    shutdown(s, SD_SEND);
    closesocket(s);
}
int PollOne(Socket s, int timeout_ms) {
    WSAPOLLFD p{s, POLLRDNORM, 0};
    return WSAPoll(&p, 1, timeout_ms);
}
#else
using Socket = int;
using AddrLen = socklen_t;
const Socket kInvalid = -1;
void StartSockets() {}
void CloseSocket(Socket s) { close(s); }
int PollOne(Socket s, int timeout_ms) {
    pollfd p{s, POLLIN, 0};
    return ::poll(&p, 1, timeout_ms);
}
#endif

long Receive(Socket s, char* buf, std::size_t size) {
    return static_cast<long>(recv(s, buf, static_cast<int>(size), 0));
}

// Writes all of `text`; false once the client is gone.
bool SendAll(Socket s, const std::string& text) {
#ifdef MSG_NOSIGNAL
    const int flags = MSG_NOSIGNAL;
#else
    const int flags = 0;
#endif
    std::size_t sent = 0;
    while (sent < text.size()) {
        const long n = static_cast<long>(send(s, text.data() + sent, static_cast<int>(text.size() - sent), flags));
        if (n <= 0) return false;
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

void NoSigpipe([[maybe_unused]] Socket s) {
#ifdef SO_NOSIGPIPE
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
}

std::string Decode(const std::string& s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '+') {
            out.push_back(' ');
        } else if (s[i] == '%' && i + 2 < s.size()) {
            out.push_back(static_cast<char>(std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16)));
            i += 2;
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

const char* MakeReason(int status) { return status < 300 ? "OK" : status < 500 ? "Client Error" : "Server Error"; }

}  // namespace

std::string Request::Param(const std::string& name) const {
    for (const auto& [k, v] : query) {
        if (k == name) return v;
    }
    return {};
}

bool Request::HasParam(const std::string& name) const {
    for (const auto& kv : query) {
        if (kv.first == name) return true;
    }
    return false;
}

std::string Request::header(const std::string& name) const {
    const auto it = headers.find(Lower(name));
    return it == headers.end() ? std::string() : it->second;
}

MockServer::MockServer(Handler handler) : handler_(std::move(handler)) {
    StartSockets();
    const Socket s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == kInvalid) throw std::runtime_error("mock server: cannot create a socket");
    listen_fd_ = static_cast<std::intptr_t>(s);
#ifndef _WIN32
    // On Windows SO_REUSEADDR lets another socket take the port; the default is right there.
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
#endif
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || listen(s, 64) != 0) {
        CloseSocket(s);
        throw std::runtime_error("mock server: cannot listen");
    }
    AddrLen len = sizeof(addr);
    getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len);
    port_ = ntohs(addr.sin_port);
    acceptor_ = std::thread([this] { Serve(); });
}

MockServer::~MockServer() {
    stop_ = true;
    acceptor_.join();
    CloseSocket(static_cast<Socket>(listen_fd_));
    for (auto& w : workers_) w.thread.join();
}

std::vector<Request> MockServer::requests() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return requests_;
}

std::vector<Request> MockServer::Requests(const std::string& suffix) const {
    std::vector<Request> out;
    for (auto& r : requests()) {
        if (r.path.size() >= suffix.size() &&
            r.path.compare(r.path.size() - suffix.size(), suffix.size(), suffix) == 0) {
            out.push_back(std::move(r));
        }
    }
    return out;
}

void MockServer::Serve() {
    const Socket listener = static_cast<Socket>(listen_fd_);
    while (!stop_) {
        if (PollOne(listener, 20) <= 0) continue;
        const Socket s = accept(listener, nullptr, nullptr);
        if (s == kInvalid) continue;
        const auto fd = static_cast<std::intptr_t>(s);
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto it = workers_.begin(); it != workers_.end();) {
            if (it->done->load()) {
                it->thread.join();
                it = workers_.erase(it);
            } else {
                ++it;
            }
        }
        auto done = std::make_shared<std::atomic<bool>>(false);
        try {
            workers_.push_back({std::thread([this, fd, done] {
                                    Handle(fd);
                                    done->store(true);
                                }),
                                done});
        } catch (const std::system_error&) {
            // The process is out of threads: refuse this connection, as a saturated server would, rather than
            // let the exception end the acceptor thread and the whole test run.
            CloseSocket(s);
        }
    }
}

void MockServer::Handle(std::intptr_t raw) {
    const Socket fd = static_cast<Socket>(raw);
    std::string data;
    char buf[8192];
    std::size_t header_end = std::string::npos;
    while (header_end == std::string::npos) {
        const long n = Receive(fd, buf, sizeof(buf));
        if (n <= 0) return void(CloseSocket(fd));
        data.append(buf, static_cast<std::size_t>(n));
        header_end = data.find("\r\n\r\n");
    }
    Request req;
    const std::string head = data.substr(0, header_end);
    std::size_t line_end = head.find("\r\n");
    const std::string first = head.substr(0, line_end);
    const std::size_t sp1 = first.find(' ');
    const std::size_t sp2 = first.find(' ', sp1 + 1);
    req.method = first.substr(0, sp1);
    const std::string target = first.substr(sp1 + 1, sp2 - sp1 - 1);
    const std::size_t q = target.find('?');
    req.raw_path = target.substr(0, q);
    req.path = Decode(req.raw_path);
    if (q != std::string::npos) {
        req.raw_query = target.substr(q + 1);
        std::size_t start = 0;
        while (start <= req.raw_query.size()) {
            std::size_t amp = req.raw_query.find('&', start);
            if (amp == std::string::npos) amp = req.raw_query.size();
            const std::string pair = req.raw_query.substr(start, amp - start);
            const std::size_t eq = pair.find('=');
            if (!pair.empty())
                req.query.emplace_back(Decode(pair.substr(0, eq)),
                                       eq == std::string::npos ? "" : Decode(pair.substr(eq + 1)));
            start = amp + 1;
        }
    }
    while (line_end != std::string::npos && line_end < head.size()) {
        const std::size_t next = head.find("\r\n", line_end + 2);
        const std::string line =
            head.substr(line_end + 2, next == std::string::npos ? std::string::npos : next - line_end - 2);
        const std::size_t colon = line.find(':');
        if (colon != std::string::npos) {
            std::size_t v = colon + 1;
            while (v < line.size() && line[v] == ' ') ++v;
            req.headers[Lower(line.substr(0, colon))] = line.substr(v);
        }
        line_end = next;
    }
    const std::size_t length = req.headers.count("content-length") ? std::stoul(req.headers["content-length"]) : 0;
    req.body = data.substr(header_end + 4);
    while (req.body.size() < length) {
        const long n = Receive(fd, buf, sizeof(buf));
        if (n <= 0) break;
        req.body.append(buf, static_cast<std::size_t>(n));
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        requests_.push_back(req);
    }
    const Response res = handler_(req);
    if (res.delay_ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(res.delay_ms));
    NoSigpipe(fd);
    if (res.stream) {
        const auto write_all = [fd](const std::string& text) { return SendAll(fd, text); };
        if (write_all("HTTP/1.1 " + std::to_string(res.status) + " " + MakeReason(res.status) +
                      "\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n")) {
            res.stream(write_all);
        }
        CloseSocket(fd);
        return;
    }
    std::string extra_headers;
    for (const auto& header : res.headers) extra_headers += header.first + ": " + header.second + "\r\n";
    const std::string out = "HTTP/1.1 " + std::to_string(res.status) + " " + MakeReason(res.status) +
                            "\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(res.body.size()) +
                            "\r\n" + extra_headers + "Connection: close\r\n\r\n" + res.body;
    SendAll(fd, out);
    CloseSocket(fd);
}

int ClosedPort() {
    StartSockets();
    const Socket fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd == kInvalid) throw std::runtime_error("mock server: cannot create a socket");
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    AddrLen len = sizeof(addr);
    getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len);
    CloseSocket(fd);
    return ntohs(addr.sin_port);
}

}  // namespace split_test
