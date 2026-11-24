#ifndef SPLIT_TESTS_MOCK_SERVER_HPP_
#define SPLIT_TESTS_MOCK_SERVER_HPP_

#include <atomic>
#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace split_test {

// Minimal HTTP/1.1 server on 127.0.0.1 for runtime tests. One request per connection; each
// connection is served on its own thread. POSIX sockets or Winsock.

struct Request {
    std::string method;
    std::string path;
    std::string raw_query;
    std::vector<std::pair<std::string, std::string>> query;  // decoded, in order
    std::map<std::string, std::string> headers;              // lower-case names
    std::string body;
    std::string raw_path;  // encoded path as received on the wire

    std::string Param(const std::string& name) const;  // empty when missing
    bool HasParam(const std::string& name) const;
    std::string header(const std::string& name) const;  // empty when missing
};

// Writes one chunk of a streamed response; false once the client is gone.
using Writer = std::function<bool(const std::string&)>;

struct Response {
    Response() = default;
    Response(int s, std::string b = {}, int delay = 0) : status(s), body(std::move(b)), delay_ms(delay) {}

    int status = 200;
    std::string body;
    int delay_ms = 0;
    // When set, the headers go out without a length and this writes the body until it returns.
    std::function<void(const Writer&)> stream;
    std::map<std::string, std::string> headers;
};

class MockServer {
public:
    using Handler = std::function<Response(const Request&)>;

    explicit MockServer(Handler handler);
    ~MockServer();
    MockServer(const MockServer&) = delete;
    MockServer& operator=(const MockServer&) = delete;

    std::string Url() const { return "http://127.0.0.1:" + std::to_string(port_); }
    std::vector<Request> requests() const;
    // Requests whose path ends with `suffix`.
    std::vector<Request> Requests(const std::string& suffix) const;

private:
    void Serve();
    void Handle(std::intptr_t fd);

    Handler handler_;
    std::intptr_t listen_fd_ = -1;  // a socket descriptor, or a Winsock SOCKET
    int port_ = 0;
    std::atomic<bool> stop_{false};
    std::thread acceptor_;
    mutable std::mutex mutex_;
    std::vector<Request> requests_;
    // One thread per accepted connection. A finished thread keeps its stack mapped until it is joined, which
    // adds up on a 32-bit address space, so Serve joins the finished ones before it starts another.
    struct Worker {
        std::thread thread;
        std::shared_ptr<std::atomic<bool>> done;
    };
    std::list<Worker> workers_;
};

// A port nothing listens on.
int ClosedPort();

}  // namespace split_test

#endif
