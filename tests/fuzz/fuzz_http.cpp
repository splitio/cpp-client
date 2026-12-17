// libFuzzer target: the HTTP layer. Three things the service, or anything between the device and it,
// controls: the bytes of an HTTP response (status line, headers, chunking, compression, truncation), the
// bytes of a streaming (SSE) response, and the strings that end up in URLs and log lines.
//
// The first byte picks the entry point; the rest is the input.
//   0      URL building, percent-encoding, certificate pinning and the log scrubbers, with their invariants
//   1      the SSE line decoder, with every event it yields handed to the event parser
//   2..5   a real HttpClient (libcurl) talking over loopback to a server that answers with the input,
//          verbatim: GET, GET by path, POST, and a streamed GET
//
// Redirects the response asks for are rewritten to point back at the loopback server, so the fuzzer never
// reaches another host.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "core/error.hpp"
#include "core/push.hpp"
#include "runtime/config.hpp"
#include "runtime/http.hpp"
#include "server_config.hpp"

namespace {

using namespace split::runtime;

[[noreturn]] void Violation(const char* what) {
    std::fprintf(stderr, "invariant violated: %s\n", what);
    std::abort();
}

// ---------------------------------------------------------------------------------------------------
// A loopback server that answers every connection with the same bytes.

class RawServer {
public:
    RawServer() {
        fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        int one = 1;
        ::setsockopt(fd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        if (::bind(fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || ::listen(fd_, 16) != 0) {
            std::fprintf(stderr, "cannot listen on loopback\n");
            std::abort();
        }
        socklen_t len = sizeof(addr);
        ::getsockname(fd_, reinterpret_cast<sockaddr*>(&addr), &len);
        port_ = ntohs(addr.sin_port);
        thread_ = std::thread([this] { Loop(); });
        thread_.detach();
    }

    std::string Url() const { return "http://127.0.0.1:" + std::to_string(port_); }

    void SetAnswer(std::string bytes) {
        std::lock_guard<std::mutex> lock(mutex_);
        answer_ = Rewrite(std::move(bytes));
    }

private:
    // Points every Location header back at this server.
    std::string Rewrite(std::string bytes) const {
        std::string lower = bytes;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const std::string target = " " + Url() + "/redirect";
        std::size_t from = 0;
        while ((from = lower.find("ocation:", from)) != std::string::npos) {
            const std::size_t value = from + 8;
            const std::size_t end = lower.find_first_of("\r\n", value);
            const std::size_t stop = end == std::string::npos ? lower.size() : end;
            bytes.replace(value, stop - value, target);
            lower.replace(value, stop - value, target);
            from = value + target.size();
        }
        return bytes;
    }

    static bool ReadRequest(int client) {
        timeval tv{2, 0};
        ::setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        std::string data;
        char buf[4096];
        std::size_t body_start = std::string::npos;
        std::size_t content_length = 0;
        while (true) {
            if (body_start == std::string::npos) {
                const auto end = data.find("\r\n\r\n");
                if (end != std::string::npos) {
                    body_start = end + 4;
                    std::string head = data.substr(0, end);
                    std::transform(head.begin(), head.end(), head.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    const auto cl = head.find("content-length:");
                    if (cl != std::string::npos) content_length = std::strtoull(head.c_str() + cl + 15, nullptr, 10);
                }
            }
            if (body_start != std::string::npos && data.size() >= body_start + content_length) return true;
            const ssize_t n = ::recv(client, buf, sizeof(buf), 0);
            if (n <= 0) return false;
            data.append(buf, static_cast<std::size_t>(n));
        }
    }

    void Loop() {
        while (true) {
            const int client = ::accept(fd_, nullptr, nullptr);
            if (client < 0) continue;
            if (ReadRequest(client)) {
                std::string answer;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    answer = answer_;
                }
                std::size_t sent = 0;
                while (sent < answer.size()) {
                    const ssize_t n = ::send(client, answer.data() + sent, answer.size() - sent, 0);
                    if (n <= 0) break;
                    sent += static_cast<std::size_t>(n);
                }
            }
            ::shutdown(client, SHUT_RDWR);
            ::close(client);
        }
    }

    int fd_ = -1;
    int port_ = 0;
    std::thread thread_;
    std::mutex mutex_;
    std::string answer_;
};

RawServer& Server() {
    static RawServer server;
    return server;
}

// ---------------------------------------------------------------------------------------------------

std::string Unescape(std::string_view encoded) {
    std::string out;
    for (std::size_t i = 0; i < encoded.size(); ++i) {
        if (encoded[i] != '%') {
            out.push_back(encoded[i]);
            continue;
        }
        if (i + 2 >= encoded.size()) Violation("truncated percent escape");
        const auto hex = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            Violation("percent escape is not upper-case hex");
        };
        out.push_back(static_cast<char>(hex(encoded[i + 1]) * 16 + hex(encoded[i + 2])));
        i += 2;
    }
    return out;
}

// Splits the input at NUL bytes into at most `count` strings.
std::vector<std::string> Parts(std::string_view input, std::size_t count) {
    std::vector<std::string> parts;
    while (parts.size() + 1 < count) {
        const auto nul = input.find('\0');
        if (nul == std::string_view::npos) break;
        parts.emplace_back(input.substr(0, nul));
        input.remove_prefix(nul + 1);
    }
    parts.emplace_back(input);
    parts.resize(count);
    return parts;
}

void FuzzUrlsAndScrubbers(std::string_view input) {
    const auto p = Parts(input, 4);

    const std::string encoded = PercentEncode(p[0]);
    for (unsigned char c : encoded) {
        const bool plain = std::isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~';
        if (!plain && c != '%' && !std::isxdigit(c)) Violation("percent-encoding left a reserved character");
    }
    if (Unescape(encoded) != p[0]) Violation("percent-encoding does not round-trip");

    try {
        const std::string url = BuildUrl(p[0], p[1], {{p[2], p[3]}, {p[1], p[0]}});
        std::string base = p[0];
        while (!base.empty() && base.back() == '/') base.pop_back();
        if (url.compare(0, base.size(), base) != 0) Violation("URL does not start with the base");
        const auto tail = url.substr(base.size());
        if (std::count(tail.begin(), tail.end(), '?') > 1) Violation("more than one query in a URL");
        for (unsigned char c : tail) {
            if (c <= 32 || c == 127 || c == '#') Violation("URL tail has a character that needs encoding");
        }
        TlsConfig tls;
        tls.pinned_public_keys[p[1]] = {p[2], p[3]};
        tls.pinned_public_keys["*.example.com"] = {"sha256//a;b", ""};
        const std::string pins = PinsForUrl(tls, url).pins;
        if (!pins.empty() && (pins.front() == ';' || pins.back() == ';' || pins.find(";;") != std::string::npos)) {
            Violation("pin list has an empty pin");
        }
    } catch (const HttpError&) {
    }

    const std::string key = p[1];
    if (key.size() >= 9 && key.find('*') == std::string::npos &&
        ScrubKey("error for " + key + " (retrying)", key).find(key) != std::string::npos) {
        Violation("a scrubbed log line still has the SDK key");
    }
    const std::string scrubbed = ScrubQuery(p[0] + "?" + p[1] + "?" + p[2]);
    for (std::size_t at = scrubbed.find('?'); at != std::string::npos; at = scrubbed.find('?', at + 1)) {
        if (scrubbed.compare(at, 11, "?<redacted>") != 0) Violation("a query survived scrubbing");
    }
    NameFromIp(p[0]);
}

void FuzzSseDecoder(std::string_view input) {
    split::core::SseDecoder decoder;
    std::size_t from = 0;
    try {
        while (from <= input.size()) {
            const auto nl = input.find('\n', from);
            const auto line = input.substr(from, nl == std::string_view::npos ? std::string_view::npos : nl - from);
            if (auto event = decoder.PushLine(line)) {
                try {
                    split::core::ParseIncomingEvent(event->event.value_or(""), event->data.value_or(""));
                } catch (const split::core::ParseError&) {
                }
            }
            if (nl == std::string_view::npos) break;
            from = nl + 1;
        }
    } catch (const std::exception&) {
    }
}

RuntimeConfig FuzzConfig() {
    RuntimeConfig config = ServerRuntimeConfig("fuzz-sdk-key-0123456789");
    config.machine_ip = "10.0.0.1";
    config.machine_name = "fuzz-host";
    config.connect_timeout = std::chrono::milliseconds(500);
    config.read_timeout = std::chrono::milliseconds(1000);
    config.max_response_bytes = 64 * 1024;
    return config;
}

void FuzzWire(std::uint8_t entry, std::string_view input) {
    Server().SetAnswer(std::string(input));
    static const HttpClient client(FuzzConfig());
    const std::string base = Server().Url() + "/api";
    try {
        switch (entry % 4) {
            case 0: client.Get(base, "splitChanges", {{"s", "1.3"}, {"since", "-1"}}, {}); break;
            case 1: client.GetPath(base, {"memberships", "key/with/slash"}, {}, {{"X-Extra", "1"}}); break;
            case 2: client.Post(base, "testImpressions/bulk", "[]", {}); break;
            default: {
                split::core::SseDecoder decoder;
                std::string pending;
                std::size_t seen = 0;
                const StreamSink sink = [&](std::string_view chunk) {
                    seen += chunk.size();
                    pending.append(chunk);
                    for (auto nl = pending.find('\n'); nl != std::string::npos; nl = pending.find('\n')) {
                        try {
                            if (auto event = decoder.PushLine(std::string_view(pending).substr(0, nl))) {
                                split::core::ParseIncomingEvent(event->event.value_or(""), event->data.value_or(""));
                            }
                        } catch (const std::exception&) {
                        }
                        pending.erase(0, nl + 1);
                    }
                    return seen < 1024 * 1024;
                };
                client.Stream(base, "sse", {{"channels", "a"}}, {}, std::chrono::milliseconds(1000), sink,
                              [] { return false; });
            }
        }
    } catch (const HttpError&) {
    }
}

}  // namespace

extern "C" int LLVMFuzzerInitialize(int*, char***) {
    ::signal(SIGPIPE, SIG_IGN);
    Server();
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size < 1) return 0;
    const std::string_view input(reinterpret_cast<const char*>(data) + 1, size - 1);
    switch (data[0] % 6) {
        case 0: FuzzUrlsAndScrubbers(input); break;
        case 1: FuzzSseDecoder(input); break;
        default: FuzzWire(data[0] / 6, input); break;
    }
    return 0;
}
