// A shared split_sdk in a process that also loads another PCRE2 and hiredis
// (shared_isolation_other.cpp, which counts every call). With SPLIT_ISOLATION_PRELOADED the other
// library is loaded first: the SDK must still run its own bundled copy. Otherwise it is loaded
// after the SDK: the application's own calls must reach it, not the SDK's copy.

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <string>

#include "split/version.hpp"
#ifdef SPLIT_ISOLATION_PCRE2
#include "core/regex.hpp"
#endif
#ifdef SPLIT_ISOLATION_HIREDIS
#include "server_side/redis.hpp"
#endif

extern "C" {
int split_isolation_other_calls();
void* pcre2_compile_8(const unsigned char*, std::size_t, std::uint32_t, int*, std::size_t*, void*);
void* redisConnectWithTimeout(const char*, int, timeval);
char* sdsnew(const char*);
}

namespace {

int failures = 0;

void Expect(bool ok, const std::string& what) {
    if (!ok) {
        ++failures;
        std::fprintf(stderr, "FAILED: %s\n", what.c_str());
    }
}

[[maybe_unused]] void ExpectCalls(int want, const std::string& what) {
    const int got = split_isolation_other_calls();
    Expect(got == want,
           what + " (other library calls: " + std::to_string(got) + ", expected " + std::to_string(want) + ")");
}

#ifdef SPLIT_ISOLATION_HIREDIS
// A loopback port nothing listens on.
int ClosedPort() {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t len = sizeof addr;
    ::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr);
    ::getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len);
    ::close(fd);
    return ntohs(addr.sin_port);
}
#endif

#ifdef SPLIT_ISOLATION_PCRE2
void SdkRegex() {
    try {
        const split::core::CompiledRegex regex("^ab+c$");
        Expect(regex.IsMatch("abbbc"), "the SDK regex matches abbbc");
        Expect(!regex.IsMatch("ac"), "the SDK regex does not match ac");
    } catch (const std::exception& e) {
        Expect(false, std::string("the SDK regex compiles: ") + e.what());
    }
}
#endif

#ifdef SPLIT_ISOLATION_HIREDIS
void SdkRedis() {
    split::RedisConfig config;
    config.host = "127.0.0.1";
    config.port = ClosedPort();
    config.max_retries = 0;
    std::string error;
    try {
        split::runtime::RedisBackend backend(config);
        backend.Ping();
    } catch (const std::exception& e) {
        error = e.what();
    }
    // The message comes from the bundled hiredis's connect.
    bool refused = error.find("could not connect") != std::string::npos && error.find("refused") != std::string::npos;
#ifdef __APPLE__
    // macOS hiredis can surface its TCP_NODELAY error after a refused nonblocking connect.
    refused = refused || (error.find("could not connect") != std::string::npos &&
                          error.find("TCP_NODELAY") != std::string::npos);
#endif
    Expect(refused, "the SDK's hiredis reports the refused connection: " + error);
}
#endif

}  // namespace

int main() {
    Expect(split::CommonsVersion() != nullptr, "the public API is callable");
#ifdef SPLIT_ISOLATION_PRELOADED
#ifdef SPLIT_ISOLATION_PCRE2
    SdkRegex();
    ExpectCalls(0, "the SDK regex used the bundled PCRE2");
#endif
#ifdef SPLIT_ISOLATION_HIREDIS
    SdkRedis();
    ExpectCalls(0, "the SDK Redis backend used the bundled hiredis");
#endif
#else
    [[maybe_unused]] int calls = 0;
#ifdef SPLIT_ISOLATION_PCRE2
    int code = 0;
    std::size_t offset = 0;
    pcre2_compile_8(reinterpret_cast<const unsigned char*>("a"), 1, 0, &code, &offset, nullptr);
    ExpectCalls(++calls, "the application's pcre2_compile_8 reached its own PCRE2");
    SdkRegex();
    ExpectCalls(calls, "the SDK regex used the bundled PCRE2");
#endif
#ifdef SPLIT_ISOLATION_HIREDIS
    redisConnectWithTimeout("127.0.0.1", ClosedPort(), timeval{0, 100000});
    ExpectCalls(++calls, "the application's redisConnectWithTimeout reached its own hiredis");
    sdsnew("a");
    ExpectCalls(++calls, "the application's sdsnew reached its own hiredis");
    SdkRedis();
    ExpectCalls(calls, "the SDK Redis backend used the bundled hiredis");
#endif
#endif
    if (failures == 0) std::printf("shared isolation: passed\n");
    return failures == 0 ? 0 : 1;
}
