#ifndef SPLIT_RUNTIME_API_HPP_
#define SPLIT_RUNTIME_API_HPP_

#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/json.hpp"
#include "core/push.hpp"
#include "runtime/http.hpp"

namespace split::runtime {

// `splitChanges` and `segmentChanges`, ported from `api.rs` (Python `api/splits.py`,
// `api/segments.py`).

inline constexpr const char* kSpecVersion = "1.3";
inline constexpr const char* kSpec11 = "1.1";

// The likely cause of an HTTP status the SDK services return, for log lines; empty when the status says enough.
inline std::string StatusHint(long status) {
    switch (status) {
        case 401:
        case 403:
            return " (the SDK key was refused: check that it is a valid key of the right type for this SDK and "
                   "environment)";
        case 404: return " (not found: check the configured service URLs)";
        case 429: return " (rate limited by the service)";
        default: return status >= 500 ? " (service error)" : "";
    }
}

// A non-2xx response (status set) or a transport failure (no status).
class ApiError : public std::runtime_error {
public:
    ApiError(std::optional<long> status, const std::string& message)
        : std::runtime_error(status ? "HTTP " + std::to_string(*status) + ": " + message + StatusHint(*status)
                                    : message),
          status_(status) {}
    std::optional<long> status() const noexcept { return status_; }

private:
    std::optional<long> status_;
};

// Whether an HTTP status is a client error that retrying cannot fix: a 4xx other than 408 (request
// timeout) and 429 (too many requests), which are transient like 5xx (Dart `classifyStatus`:
// `doNotRetry` against `transientRetry`).
inline bool IsClientErrorStatus(long status) noexcept {
    return status >= 400 && status < 500 && status != 408 && status != 429;
}

// Options of one fetch (`api/commons.py` `FetchOptions`).
struct FetchOptions {
    bool cache_control = false;
    // `till` query parameter, used to bypass the CDN.
    std::optional<std::int64_t> till;
    std::optional<std::string> sets;
};

struct Changes {
    std::vector<core::Json> d;
    std::int64_t s = -1;
    std::int64_t t = -1;
};

struct SplitChanges {
    Changes ff;
    Changes rbs;
};

struct SegmentChanges {
    std::vector<std::string> added;
    std::vector<std::string> removed;
    std::int64_t since = -1;
    std::int64_t till = -1;
};

// Result of a flags fetch; `clear_storage` asks the caller to drop stored definitions first.
struct FlagsFetch {
    SplitChanges changes;
    bool clear_storage = false;
};

// Segment memberships of one key (`GET /memberships/{key}`): `ms` names regular segments, `ls`
// large segments. Each namespace has its own optional change number (`cn`).
struct Memberships {
    std::vector<std::string> segments;
    std::vector<std::string> large_segments;
    std::optional<std::int64_t> segments_change_number;
    std::optional<std::int64_t> large_segments_change_number;
};

// Body parsers with serde's rules: `s`/`t` (`since`/`till`) required integers, lists optional.
// Throw ParseError.
SplitChanges ParseSplitChanges(const std::string& body);
SplitChanges ParseSplitChangesV11(const std::string& body);
SegmentChanges ParseSegmentChanges(const std::string& body);
// Strict: `ms` and `ls` objects with a `k` array of `{"n": name}` objects, `cn` an optional
// integer. Any malformed part rejects the whole body.
Memberships ParseMemberships(const std::string& body);

class SplitsApi {
public:
    // Wall-clock milliseconds; `now_ms` when empty. Tests inject one to cross the proxy check
    // interval without waiting.
    using WallClock = std::function<std::int64_t()>;

    SplitsApi(HttpClient http, std::string base, const SdkMetadata& metadata, Logger logger = {}, WallClock clock = {});

    std::string SpecVersion() const;

    // Fetches one page of flag and rule-based segment changes (`SplitsAPI.fetch_splits`). Behind a
    // Split Proxy that answers 400 to spec 1.3, falls back to 1.1 and retries 1.3 a day later.
    // That retry requests a full snapshot (`since=-1&rbSince=-1`) and sets `clear_storage`, so
    // replacing the stored definitions keeps unchanged ones. Throws ApiError.
    FlagsFetch Fetch(std::int64_t since, std::int64_t rb_since, const FetchOptions& options);

private:
    HttpResponse Get(const std::string& version, std::int64_t since, std::optional<std::int64_t> rb_since,
                     const FetchOptions& options) const;

    HttpClient http_;
    std::string base_;
    Headers metadata_;
    Logger logger_;
    WallClock clock_;
    mutable std::mutex mutex_;
    std::string version_ = kSpecVersion;
    std::int64_t last_proxy_check_ms_ = 0;
};

class SegmentsApi {
public:
    SegmentsApi(HttpClient http, std::string base, const SdkMetadata& metadata);

    // Fetches one page of segment changes (`SegmentsAPI.fetch_segment`). Throws ApiError.
    SegmentChanges Fetch(const std::string& name, std::int64_t since, const FetchOptions& options) const;

private:
    HttpClient http_;
    std::string base_;
    Headers metadata_;
};

// Client-side memberships of one key.
class MembershipsApi {
public:
    MembershipsApi(HttpClient http, std::string base, const SdkMetadata& metadata);

    // GET /memberships/{key}, the key percent-encoded as one path segment. Throws ApiError.
    Memberships Fetch(const std::string& key, const FetchOptions& options) const;

private:
    HttpClient http_;
    std::string base_;
    Headers metadata_;
};

// Streaming authentication (Python `api/auth.py`).
class AuthApi {
public:
    // `extra_query` is added to the request; client-side SDKs use it to name the keys whose
    // membership channels the token must cover (see `Flavor::AddAuthQuery`). It is asked for on
    // every request, so keys added later are covered by the next token.
    using QueryProvider = std::function<Query()>;
    AuthApi(HttpClient http, std::string base, const SdkMetadata& metadata, Logger logger = {},
            QueryProvider extra_query = {});
    AuthApi(HttpClient http, std::string base, const SdkMetadata& metadata, Logger logger, Query extra_query);

    // GET /v2/auth?s=1.3 plus the extra parameters. Throws ApiError.
    core::Token Authenticate() const;

private:
    HttpClient http_;
    std::string base_;
    Headers metadata_;
    Logger logger_;
    QueryProvider extra_query_;
};

}  // namespace split::runtime

#endif
