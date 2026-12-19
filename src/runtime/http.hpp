#ifndef SPLIT_RUNTIME_HTTP_HPP_
#define SPLIT_RUNTIME_HTTP_HPP_

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "runtime/config.hpp"

namespace split::runtime {

// HTTP client shared by every Split API, ported from `http.rs` (Python `api/client.py`,
// `api/commons.py`), on libcurl. Calls block the calling thread; every call uses its own curl
// handle, so one client can be used from several threads.

using Header = std::pair<std::string, std::string>;
using Headers = std::vector<Header>;
using Query = std::vector<std::pair<std::string, std::string>>;

struct HttpResponse {
    long status = 0;
    std::string body;
};

// The client could not be configured, or the request failed before a status arrived. The
// message names the cause and never carries the SDK key or a URL query.
class HttpError : public std::runtime_error {
public:
    enum class Kind { kConfig, kTransport };
    HttpError(Kind kind, const std::string& message) : std::runtime_error(message), kind_(kind) {}
    Kind kind() const noexcept { return kind_; }

private:
    Kind kind_;
};

// While one of these is alive, every request the calling thread makes ends with a transport error
// when `deadline` passes, however its connect and read timeouts are set; a request started after
// the deadline fails at once. Used by `Flush(timeout)` so the timeout bounds the whole call.
// Nested ones keep the earlier deadline. Affects only the thread that created it.
class ScopedRequestDeadline {
public:
    explicit ScopedRequestDeadline(std::chrono::steady_clock::time_point deadline);
    ~ScopedRequestDeadline();
    ScopedRequestDeadline(const ScopedRequestDeadline&) = delete;
    ScopedRequestDeadline& operator=(const ScopedRequestDeadline&) = delete;

private:
    std::optional<std::chrono::steady_clock::time_point> previous_;
};

// The calling thread's request deadline, if a `ScopedRequestDeadline` is alive on it.
std::optional<std::chrono::steady_clock::time_point> CurrentRequestDeadline();

// SDK version, machine name and machine IP (`client/util.py` `get_metadata`).
struct SdkMetadata {
    std::string sdk_version;
    std::string machine_name;
    std::string machine_ip;

    static SdkMetadata FromConfig(const RuntimeConfig& config);
    // Machine headers are sent only when the IP is known.
    Headers headers() const;
};

// Receives the body of a streaming response chunk by chunk; returns false to stop.
using StreamSink = std::function<bool(std::string_view chunk)>;

// How a streaming response ended.
struct StreamEnd {
    enum class Reason {
        // The server closed the connection, or the transfer failed after the status arrived.
        kClosed,
        // The sink returned false.
        kCaller,
        // No byte for the idle timeout.
        kIdle,
        // The stop check returned true.
        kStopped,
    };
    Reason reason = Reason::kClosed;
    long status = 0;
    std::string message;
};

// Called after every completed request with the status, latency and end time in ms.
using RequestObserver = std::function<void(long status, std::int64_t latency_ms, std::int64_t end_ms)>;

class HttpClient {
public:
    // Throws HttpError(Config) when the configuration cannot be used.
    explicit HttpClient(const RuntimeConfig& config);

    // Copy of this client that reports every request to `observer`.
    HttpClient Observed(RequestObserver observer) const;

    // Copy of this client whose requests fail with a transport error, within about a second,
    // once `flag` is set. Used to bound shutdown.
    HttpClient Abortable(std::shared_ptr<const std::atomic<bool>> flag) const;

    // GET `base/path?query` with the basic headers plus `extra`. Throws HttpError.
    HttpResponse Get(std::string_view base, std::string_view path, const Query& query, const Headers& extra) const;

    // GET with individually encoded path components. A target containing '/' stays
    // one component rather than becoming a different API route.
    HttpResponse GetPath(std::string_view base, const std::vector<std::string>& components, const Query& query,
                         const Headers& extra) const;

    // POST a JSON body to `base/path` with the basic headers plus `extra`. Throws HttpError.
    HttpResponse Post(std::string_view base, std::string_view path, const std::string& json_body,
                      const Headers& extra) const;

    // GET a long-lived response (server-sent events). Each chunk of a 2xx response goes to `sink`;
    // returning false ends the transfer. No byte for `idle`, or `stop` returning true (checked
    // about once a second), ends it too. A non-2xx body is discarded. Never compressed. Throws
    // HttpError when the request fails before a status arrives.
    StreamEnd Stream(std::string_view base, std::string_view path, const Query& query, const Headers& extra,
                     std::chrono::milliseconds idle, const StreamSink& sink, const std::function<bool()>& stop) const;

private:
    struct Settings;
    // `label` names the request in log lines without the SDK key, the query string or a target key.
    HttpResponse Send(const std::string& url, const std::string& label, const std::string* body,
                      const Headers& extra) const;
    long Perform(const std::string& url, const std::string* body, const Headers& extra,
                 size_t (*write_fn)(char*, size_t, size_t, void*), void* write_data, long low_speed_seconds,
                 const std::function<bool()>* stop, bool compressed, void** handle_out = nullptr) const;

    std::shared_ptr<const Settings> settings_;
    RequestObserver observer_;
    std::shared_ptr<const std::atomic<bool>> abort_;
};

// `base` + `/` + `path`, then the query in the given order. Path segments and query values are
// percent-encoded. Throws HttpError(Config) for a base that is not an http(s) URL.
std::string BuildUrl(std::string_view base, std::string_view path, const Query& query);

// Percent-encodes everything except RFC 3986 unreserved characters.
std::string PercentEncode(std::string_view text);

// The pins configured for a URL's host. `matched` is false when no configured pattern matches the host (nothing
// to pin). When it is true, `pins` is the libcurl pin string (`;`-separated `sha256//...` pins); it is empty when
// no matching entry has a usable pin, and the request must then fail rather than go unpinned. The host and the
// patterns are compared case-insensitively and ignoring one trailing dot.
struct PinLookup {
    bool matched = false;
    std::string pins;
};
PinLookup PinsForUrl(const TlsConfig& tls, const std::string& url);

// Why the configured pins cannot be used (an empty list, an empty pin, or a pin containing ';'), or nullopt.
std::optional<std::string> PinConfigProblem(const TlsConfig& tls);

// Replaces the SDK key in `text` with its masked form.
std::string ScrubKey(std::string_view text, std::string_view sdk_key);

// Replaces every URL query in `text` with `?<redacted>`, up to the next space or `)`.
std::string ScrubQuery(std::string_view text);

// Python `_get_hostname`: "unknown" for an unknown IP, otherwise `ip-` and the IP with `.` -> `-`.
std::string NameFromIp(std::string_view ip);

}  // namespace split::runtime

#endif
