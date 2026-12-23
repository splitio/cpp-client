#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#endif

#include "runtime/http.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <limits>
#include <mutex>
#include <optional>
#include <string_view>

#include <curl/curl.h>

#include "runtime/flavor.hpp"
#include "runtime/net.hpp"

namespace split::runtime {

namespace {

// Headers the SDK sets itself; the header hook cannot override them.
constexpr std::array<const char*, 9> kReservedHeaders = {
    "authorization",     "content-type",        "cache-control",     "accept-encoding",        "splitsdkversion",
    "splitsdkmachineip", "splitsdkmachinename", "splitsdkclientkey", "splitsdkimpressionsmode"};

std::string Lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool Reserved(std::string_view name) {
    const std::string l = Lower(name);
    return std::any_of(kReservedHeaders.begin(), kReservedHeaders.end(), [&](const char* r) { return l == r; });
}

bool HeaderSafe(const std::string& s) { return s.find_first_of(std::string("\r\n\0", 3)) == std::string::npos; }

bool HeaderNameSafe(const std::string& name) {
    return !name.empty() && std::all_of(name.begin(), name.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
               std::string_view("!#$%&'*+-.^_`|~").find(static_cast<char>(c)) != std::string_view::npos;
    });
}

void GlobalInit() {
    static std::once_flag once;
    std::call_once(once, [] {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
            throw HttpError(HttpError::Kind::kConfig, "could not initialize libcurl");
        }
    });
}

struct ResponseBody {
    std::string text;
    std::size_t limit = 0;
    bool too_large = false;
};

size_t WriteBody(char* data, size_t size, size_t count, void* user) {
    auto& body = *static_cast<ResponseBody*>(user);
    if (size != 0 && count > std::numeric_limits<std::size_t>::max() / size) return 0;
    const auto bytes = size * count;
    if (body.limit != 0 && bytes > body.limit - body.text.size()) {
        body.too_large = true;
        return 0;
    }
    try {
        body.text.append(data, bytes);
        return bytes;
    } catch (...) {
        return 0;
    }
}

struct Easy {
    CURL* handle = curl_easy_init();
    curl_slist* headers = nullptr;
    curl_slist* proxy_headers = nullptr;
    ~Easy() {
        curl_slist_free_all(headers);
        curl_slist_free_all(proxy_headers);
        if (handle != nullptr) curl_easy_cleanup(handle);
    }
};

}  // namespace

// The least an ordinary request is given to finish, whatever the read timeout.
constexpr Millis kDefaultRequestTimeout{5 * 60 * 1000};

struct HttpClient::Settings {
    std::string sdk_key;
    long connect_timeout_ms = 0;
    long low_speed_seconds = 0;
    long overall_timeout_ms = 0;
    std::size_t max_response_bytes = 0;
    std::optional<ProxyConfig> proxy;
    TlsConfig tls;
    HeaderHook hook;
    Logger logger;
};

SdkMetadata SdkMetadata::FromConfig(const RuntimeConfig& config) {
    if (!config.flavor->ReportsHost() || !config.ip_addresses_enabled)
        return SdkMetadata{config.sdk_version, "NA", "NA"};
    // A configured name wins; otherwise the name comes from the IP, never from HOSTNAME.
    std::string ip = config.machine_ip ? *config.machine_ip : OutboundIp().value_or("unknown");
    std::string name = config.machine_name ? *config.machine_name : NameFromIp(ip);
    return SdkMetadata{config.sdk_version, std::move(name), std::move(ip)};
}

Headers SdkMetadata::headers() const {
    Headers out{{"SplitSDKVersion", sdk_version}};
    if (machine_ip != "NA" && machine_ip != "unknown") {
        out.emplace_back("SplitSDKMachineIP", machine_ip);
        out.emplace_back("SplitSDKMachineName", machine_name);
    }
    return out;
}

std::string NameFromIp(std::string_view ip) {
    if (ip == "unknown") return "unknown";
    std::string out = "ip-";
    for (char c : ip) out.push_back(c == '.' ? '-' : c);
    return out;
}

HttpClient::HttpClient(const RuntimeConfig& config) {
    GlobalInit();
    if (!HeaderSafe(config.sdk_key)) {
        throw HttpError(HttpError::Kind::kConfig, "SDK key is not a valid header value");
    }
    for (const auto* base :
         {&config.urls.sdk, &config.urls.events, &config.urls.auth, &config.urls.telemetry, &config.urls.streaming}) {
        BuildUrl(*base, "", {});
    }
    auto s = std::make_shared<Settings>();
    s->sdk_key = config.sdk_key;
    if (config.max_response_bytes) {
        if (*config.max_response_bytes == 0) {
            throw HttpError(HttpError::Kind::kConfig, "response byte limit must be greater than zero");
        }
        s->max_response_bytes = *config.max_response_bytes;
    }
    s->connect_timeout_ms = static_cast<long>(config.connect_timeout.count());
    // curl has no per-read timeout; a transfer slower than 1 byte/s for this long is aborted.
    s->low_speed_seconds = std::max<long>(1, static_cast<long>((config.read_timeout.count() + 999) / 1000));
    const Millis overall = config.request_timeout
                               ? *config.request_timeout
                               : std::max(kDefaultRequestTimeout, ClampDuration(config.read_timeout) * 60);
    s->overall_timeout_ms = static_cast<long>(std::max(ClampDuration(overall), Millis(1)).count());
    s->proxy = config.proxy;
    s->tls = config.tls;
    s->hook = config.header_hook;
    s->logger = config.logger.WithComponent("http");
    if (s->proxy && s->proxy->url.rfind("http://", 0) != 0 && s->proxy->url.rfind("https://", 0) != 0) {
        throw HttpError(HttpError::Kind::kConfig, "proxy URL must start with http:// or https://");
    }
    settings_ = std::move(s);
}

HttpClient HttpClient::Observed(RequestObserver observer) const {
    HttpClient copy = *this;
    copy.observer_ = std::move(observer);
    return copy;
}

HttpClient HttpClient::Abortable(std::shared_ptr<const std::atomic<bool>> flag) const {
    HttpClient copy = *this;
    copy.abort_ = std::move(flag);
    return copy;
}

HttpResponse HttpClient::Get(std::string_view base, std::string_view path, const Query& query,
                             const Headers& extra) const {
    const std::string url = BuildUrl(base, path, query);
    // Built only for DEBUG, its only reader (here and in Send, which skips its lines when DEBUG was turned on after
    // the request started): scrubbing the URL costs a parse on every request.
    const std::string label = settings_->logger.Enabled(LogLevel::kDebug) ? "GET " + ScrubQuery(url) : std::string();
    if (!label.empty()) settings_->logger.Debug(label);
    return Send(url, label, nullptr, extra);
}

HttpResponse HttpClient::Post(std::string_view base, std::string_view path, const std::string& json_body,
                              const Headers& extra) const {
    const std::string url = BuildUrl(base, path, {});
    const std::string label = settings_->logger.Enabled(LogLevel::kDebug) ? "POST " + ScrubQuery(url) : std::string();
    if (!label.empty()) settings_->logger.Debug(label + " (" + std::to_string(json_body.size()) + " bytes)");
    return Send(url, label, &json_body, extra);
}

HttpResponse HttpClient::GetPath(std::string_view base, const std::vector<std::string>& components, const Query& query,
                                 const Headers& extra) const {
    std::string url = BuildUrl(base, "", {});
    for (std::size_t i = 0; i < components.size(); ++i) {
        if (i != 0) url += '/';
        // Dot-only target keys must not be interpreted as URL navigation.
        if (components[i] == ".")
            url += "%2E";
        else if (components[i] == "..")
            url += "%2E%2E";
        else
            url += PercentEncode(components[i]);
    }
    for (std::size_t i = 0; i < query.size(); ++i) {
        url += i == 0 ? '?' : '&';
        url += PercentEncode(query[i].first) + '=' + PercentEncode(query[i].second);
    }
    const std::string label = "GET target-scoped resource";
    settings_->logger.Debug(label);
    return Send(url, label, nullptr, extra);
}

namespace {

struct Share {
    CURLSH* handle = curl_share_init();
    std::array<std::mutex, CURL_LOCK_DATA_LAST> locks;
    ~Share() {
        if (handle != nullptr) curl_share_cleanup(handle);
    }
};

void ShareLock(CURL*, curl_lock_data data, curl_lock_access, void* user) {
    static_cast<Share*>(user)->locks[static_cast<std::size_t>(data)].lock();
}

void ShareUnlock(CURL*, curl_lock_data data, void* user) {
    static_cast<Share*>(user)->locks[static_cast<std::size_t>(data)].unlock();
}

// libcurl does not support sharing connections between concurrent threads, even with locks.
// A per-thread cache still reuses connections for sequential polling and delivery requests.
Share& Shared() {
    static thread_local auto share = [] {
        GlobalInit();
        auto s = std::make_unique<Share>();
        if (s->handle != nullptr) {
            curl_share_setopt(s->handle, CURLSHOPT_LOCKFUNC, ShareLock);
            curl_share_setopt(s->handle, CURLSHOPT_UNLOCKFUNC, ShareUnlock);
            curl_share_setopt(s->handle, CURLSHOPT_USERDATA, s.get());
            curl_share_setopt(s->handle, CURLSHOPT_SHARE, CURL_LOCK_DATA_DNS);
            curl_share_setopt(s->handle, CURLSHOPT_SHARE, CURL_LOCK_DATA_CONNECT);
        }
        return s;
    }();
    return *share;
}

#if LIBCURL_VERSION_NUM >= 0x074D00
void SetBlob(CURL* h, CURLoption option, const std::string& pem, const char* what) {
    curl_blob blob{const_cast<char*>(pem.data()), pem.size(), CURL_BLOB_COPY};
    const CURLcode rc = curl_easy_setopt(h, option, &blob);
    if (rc != CURLE_OK) {
        throw HttpError(HttpError::Kind::kConfig,
                        std::string(what) + " is not supported by this libcurl: " + curl_easy_strerror(rc));
    }
}
#else
#define CURLOPT_CAINFO_BLOB CURLOPT_CAINFO
#define CURLOPT_SSLCERT_BLOB CURLOPT_SSLCERT
#define CURLOPT_SSLKEY_BLOB CURLOPT_SSLKEY
void SetBlob(CURL*, CURLoption, const std::string&, const char* what) {
    throw HttpError(HttpError::Kind::kConfig, std::string(what) + " in memory needs libcurl 7.77 or later");
}
#endif

// The host of an http(s) URL, lowercase, without userinfo, port or brackets.
std::string HostOf(const std::string& url) {
    const auto scheme = url.find("://");
    if (scheme == std::string::npos) return {};
    auto begin = scheme + 3;
    auto end = url.find_first_of("/?#", begin);
    std::string authority = url.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
    if (const auto at = authority.rfind('@'); at != std::string::npos) authority.erase(0, at + 1);
    if (!authority.empty() && authority[0] == '[') {
        const auto close = authority.find(']');
        authority = authority.substr(1, close == std::string::npos ? std::string::npos : close - 1);
    } else if (const auto colon = authority.find(':'); colon != std::string::npos) {
        authority.erase(colon);
    }
    for (auto& c : authority) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return authority;
}

}  // namespace

namespace {

// Lowercase, without one trailing dot: `sdk.split.io.` is the same host as `sdk.split.io`.
std::string NormalizeHostName(std::string name) {
    for (auto& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (!name.empty() && name.back() == '.') name.pop_back();
    return name;
}

}  // namespace

std::optional<std::string> PinConfigProblem(const TlsConfig& tls) {
    for (const auto& [pattern, pins] : tls.pinned_public_keys) {
        const std::string where = "TLS public key pins for host \"" + pattern + "\": ";
        if (pins.empty()) return where + "the pin list is empty";
        for (const auto& pin : pins) {
            if (pin.empty()) return where + "a pin is empty";
            if (pin.find(';') != std::string::npos) return where + "the pin \"" + pin + "\" contains ';'";
        }
    }
    return std::nullopt;
}

// libcurl's CURLOPT_PINNEDPUBLICKEY value (`;`-separated pins) for the URL's host.
PinLookup PinsForUrl(const TlsConfig& tls, const std::string& url) {
    PinLookup out;
    if (tls.pinned_public_keys.empty()) return out;
    const std::string host = NormalizeHostName(HostOf(url));
    if (host.empty()) return out;
    for (const auto& [pattern, pins] : tls.pinned_public_keys) {
        const std::string p = NormalizeHostName(pattern);
        bool match = p == host;
        if (!match && p.rfind("*.", 0) == 0) {
            const std::string suffix = p.substr(1);  // ".example.com"
            if (host.size() > suffix.size() && host.compare(host.size() - suffix.size(), suffix.size(), suffix) == 0) {
                const std::string label = host.substr(0, host.size() - suffix.size());
                match = label.find('.') == std::string::npos;
            }
        }
        if (!match) continue;
        out.matched = true;
        for (const auto& pin : pins) {
            if (pin.empty() || pin.find(';') != std::string::npos) continue;
            if (!out.pins.empty()) out.pins += ';';
            out.pins += pin;
        }
    }
    return out;
}

namespace {

struct AbortFlags {
    const std::atomic<bool>* flag = nullptr;
    const std::function<bool()>* check = nullptr;

    bool Requested() const { return (flag && flag->load()) || (check && (*check)()); }
};

int AbortRequested(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    try {
        return static_cast<const AbortFlags*>(user)->Requested() ? 1 : 0;
    } catch (...) {
        return 1;
    }
}

struct StreamState {
    CURL* handle = nullptr;
    const StreamSink* sink = nullptr;
    long status = 0;
    bool ended_by_caller = false;
    std::chrono::steady_clock::time_point last_data = std::chrono::steady_clock::now();
};

size_t WriteStream(char* data, size_t size, size_t count, void* user) {
    auto* st = static_cast<StreamState*>(user);
    const size_t n = size * count;
    st->last_data = std::chrono::steady_clock::now();
    curl_easy_getinfo(st->handle, CURLINFO_RESPONSE_CODE, &st->status);
    if (st->status < 200 || st->status >= 300) return n;
    try {
        if ((*st->sink)(std::string_view(data, n))) return n;
    } catch (...) {
        // Never unwind a C++ exception through libcurl's C callback stack.
    }
    st->ended_by_caller = true;
    return 0;
}

void PutHeader(Headers& headers, const std::string& name, const std::string& value) {
    const std::string l = Lower(name);
    for (auto& h : headers) {
        if (Lower(h.first) == l) {
            h.second = value;
            return;
        }
    }
    headers.emplace_back(name, value);
}

}  // namespace

HttpResponse HttpClient::Send(const std::string& url, const std::string& label, const std::string* body,
                              const Headers& extra) const {
    const Logger& logger = settings_->logger;
    ResponseBody response_body{{}, settings_->max_response_bytes, false};
    const std::int64_t start = NowMs();
    try {
        // libcurl decodes compressed responses before invoking write_body, so this caps
        // decoded bytes as well as ordinary HTTP payloads.
        const long status =
            Perform(url, body, extra, WriteBody, &response_body, settings_->low_speed_seconds, nullptr, true);
        if (!label.empty() && logger.Enabled(LogLevel::kDebug)) {
            logger.Debug(label + " -> HTTP " + std::to_string(status) + " in " + std::to_string(NowMs() - start) +
                         " ms (" + std::to_string(response_body.text.size()) + " bytes)");
        }
        return HttpResponse{status, std::move(response_body.text)};
    } catch (const HttpError& e) {
        const bool too_large = response_body.too_large;
        if (!label.empty() && logger.Enabled(LogLevel::kDebug)) {
            logger.Debug(label + " failed after " + std::to_string(NowMs() - start) + " ms: " +
                         (too_large ? std::string("the response exceeds the configured size limit") : e.what()));
        }
        if (too_large) {
            throw HttpError(HttpError::Kind::kTransport, "HTTP response exceeds the configured device response limit");
        }
        throw;
    }
}

StreamEnd HttpClient::Stream(std::string_view base, std::string_view path, const Query& query, const Headers& extra,
                             std::chrono::milliseconds idle, const StreamSink& sink,
                             const std::function<bool()>& stop) const {
    const std::string url = BuildUrl(base, path, query);
    if (settings_->logger.Enabled(LogLevel::kDebug)) settings_->logger.Debug("GET (stream) " + ScrubQuery(url));
    StreamState st;
    st.sink = &sink;
    bool idle_hit = false;
    const std::function<bool()> check = [&] {
        if (stop && stop()) return true;
        if (std::chrono::steady_clock::now() - st.last_data > idle) idle_hit = true;
        return idle_hit;
    };
    // The idle check runs in curl's progress callback; the low-speed limit is a backstop.
    const long backstop = std::max<long>(2, static_cast<long>(idle.count() / 1000) + 2);
    StreamEnd out;
    try {
        out.status = Perform(url, nullptr, extra, WriteStream, &st, backstop, &check, false, &st.handle);
        out.reason = StreamEnd::Reason::kClosed;
    } catch (const HttpError& e) {
        out.status = st.status;
        out.message = e.what();
        if (st.ended_by_caller) {
            out.reason = StreamEnd::Reason::kCaller;
        } else if (idle_hit) {
            out.reason = StreamEnd::Reason::kIdle;
        } else if (stop && stop()) {
            out.reason = StreamEnd::Reason::kStopped;
        } else if (st.status == 0) {
            throw;
        } else {
            out.reason = StreamEnd::Reason::kClosed;
        }
    }
    return out;
}

namespace {

// The headers of one request: those from the custom header hook, then the SDK's own, which win.
Headers RequestHeaders(const HeaderHook& hook, const Logger& logger, const std::string& sdk_key, const Headers& extra) {
    Headers headers;
    if (hook) {
        std::map<std::string, std::string> custom;
        try {
            custom = hook();
        } catch (...) {
            // The exception text is not used: user code may put a credential in it.
            throw HttpError(HttpError::Kind::kTransport, "custom header callback failed");
        }
        for (const auto& [name, value] : custom) {
            if (Reserved(name)) {
                logger.Warning("Ignoring custom header " + name + ": it is set by the SDK");
            } else if (!HeaderNameSafe(name)) {
                // The name is not printed: it is not a valid header name and may hold anything.
                logger.Warning("Ignoring a custom header whose name is not a valid HTTP header name");
            } else if (!HeaderSafe(value)) {
                // The value is never printed: it may be a credential.
                logger.Warning("Ignoring custom header " + name +
                               ": its value contains line breaks or other "
                               "control characters");
            } else {
                PutHeader(headers, name, value);
            }
        }
    }
    PutHeader(headers, "Content-Type", "application/json");
    PutHeader(headers, "Authorization", "Bearer " + sdk_key);
    for (const auto& [name, value] : extra) {
        if (HeaderNameSafe(name) && HeaderSafe(value)) PutHeader(headers, name, value);
    }
    PutHeader(headers, "Expect", "");
    return headers;
}

void AddHeaderLines(Easy& easy, const Headers& headers) {
    for (const auto& [name, value] : headers) {
        const std::string line = value.empty() ? name + ":" : name + ": " + value;
        easy.headers = curl_slist_append(easy.headers, line.c_str());
    }
}

void SetUrl(CURL* h, const std::string& url) {
    curl_easy_setopt(h, CURLOPT_URL, url.c_str());
    // Target keys are URL components, not navigation: preserve encoded "." and ".." segments.
    curl_easy_setopt(h, CURLOPT_PATH_AS_IS, 1L);
}

// Set at runtime for every request, not only at compile time: the request and every redirect target use https when
// the URL is https (the SDK key is never sent in cleartext after a redirect), and http or https when the URL is
// http (a localhost or test server). The _STR options need libcurl 7.85; older versions use the bitmask options.
void RestrictProtocols(CURL* h, const std::string& url) {
    const bool secure = url.rfind("https://", 0) == 0;
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(h, CURLOPT_PROTOCOLS_STR, secure ? "https" : "http,https");
    curl_easy_setopt(h, CURLOPT_REDIR_PROTOCOLS_STR, secure ? "https" : "http,https");
#else
    const long allowed =
        secure ? static_cast<long>(CURLPROTO_HTTPS) : static_cast<long>(CURLPROTO_HTTP | CURLPROTO_HTTPS);
    curl_easy_setopt(h, CURLOPT_PROTOCOLS, allowed);
    curl_easy_setopt(h, CURLOPT_REDIR_PROTOCOLS, allowed);
#endif
}

void SetPostBody(CURL* h, const std::string& body) {
    curl_easy_setopt(h, CURLOPT_POST, 1L);
    curl_easy_setopt(h, CURLOPT_POSTFIELDS, body.data());
    curl_easy_setopt(h, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(body.size()));
}

void ApplyProxy(Easy& easy, const ProxyConfig& proxy) {
    CURL* h = easy.handle;
    curl_easy_setopt(h, CURLOPT_PROXY, proxy.url.c_str());
    if (proxy.bearer_token) {
        std::string token;
        try {
            token = proxy.bearer_token();
        } catch (...) {
            // The exception text is not used: user code may put a credential in it.
            throw HttpError(HttpError::Kind::kTransport, "proxy authorization callback failed");
        }
        if (!HeaderSafe(token)) {
            throw HttpError(HttpError::Kind::kConfig, "proxy bearer token is not a valid header value");
        }
        easy.proxy_headers = curl_slist_append(easy.proxy_headers, ("Proxy-Authorization: Bearer " + token).c_str());
        curl_easy_setopt(h, CURLOPT_PROXYHEADER, easy.proxy_headers);
        curl_easy_setopt(h, CURLOPT_HEADEROPT, CURLHEADER_SEPARATE);
    } else if (proxy.basic_auth) {
        curl_easy_setopt(h, CURLOPT_PROXYAUTH, CURLAUTH_BASIC);
        curl_easy_setopt(h, CURLOPT_PROXYUSERNAME, proxy.basic_auth->first.c_str());
        curl_easy_setopt(h, CURLOPT_PROXYPASSWORD, proxy.basic_auth->second.c_str());
    }
}

// A custom CA bundle replaces the default trust: libcurl keeps its compiled-in CA file and
// directory (for example /etc/ssl/certs on Debian) unless they are cleared, which would make the
// custom bundle only an addition. Apple's Secure Transport backend ignores an in-memory bundle
// without reporting it, so it is refused rather than silently trusting the system store.
void ApplyCustomCa(CURL* h, const std::string& pem) {
    const curl_version_info_data* info = curl_version_info(CURLVERSION_NOW);
    if (info != nullptr && info->ssl_version != nullptr &&
        std::string_view(info->ssl_version).find("SecureTransport") != std::string_view::npos) {
        throw HttpError(HttpError::Kind::kConfig,
                        "a custom CA bundle is not supported by this libcurl TLS backend (Secure Transport)");
    }
    curl_easy_setopt(h, CURLOPT_CAINFO, nullptr);
    curl_easy_setopt(h, CURLOPT_CAPATH, nullptr);
    SetBlob(h, CURLOPT_CAINFO_BLOB, pem, "a custom CA bundle");
}

// Custom CA bundle, public key pins and the client certificate.
void ApplyTls(CURL* h, const TlsConfig& tls, const std::string& url) {
    if (tls.ca_pem) ApplyCustomCa(h, *tls.ca_pem);
    if (const PinLookup lookup = PinsForUrl(tls, url); lookup.matched) {
        // A host with configured pins but none usable never connects unpinned.
        if (lookup.pins.empty()) {
            throw HttpError(HttpError::Kind::kConfig,
                            "public key pins are configured for this host but none is usable");
        }
        if (curl_easy_setopt(h, CURLOPT_PINNEDPUBLICKEY, lookup.pins.c_str()) != CURLE_OK) {
            throw HttpError(HttpError::Kind::kConfig,
                            "public key pinning is not supported by this libcurl TLS backend or the pin is malformed");
        }
    }
    if (tls.client_identity_pem) {
        curl_easy_setopt(h, CURLOPT_SSLCERTTYPE, "PEM");
        curl_easy_setopt(h, CURLOPT_SSLKEYTYPE, "PEM");
        SetBlob(h, CURLOPT_SSLCERT_BLOB, *tls.client_identity_pem, "a client certificate");
        SetBlob(h, CURLOPT_SSLKEY_BLOB, *tls.client_identity_pem, "a client key");
    }
}

}  // namespace

namespace {
thread_local std::optional<std::chrono::steady_clock::time_point> t_request_deadline;
}  // namespace

ScopedRequestDeadline::ScopedRequestDeadline(std::chrono::steady_clock::time_point deadline)
    : previous_(t_request_deadline) {
    t_request_deadline = previous_ ? std::min(*previous_, deadline) : deadline;
}

ScopedRequestDeadline::~ScopedRequestDeadline() { t_request_deadline = previous_; }

std::optional<std::chrono::steady_clock::time_point> CurrentRequestDeadline() { return t_request_deadline; }

namespace {

// `limit_ms` (0 for none), cut to the time left until the flush deadline when one is active and sooner. Throws when
// that deadline has already passed, before anything is sent.
long TimeoutWithinDeadline(long limit_ms) {
    const auto deadline = CurrentRequestDeadline();
    if (!deadline) return limit_ms;
    const auto left =
        std::chrono::duration_cast<std::chrono::milliseconds>(*deadline - std::chrono::steady_clock::now());
    if (left.count() <= 0)
        throw HttpError(HttpError::Kind::kTransport, "HTTP request not sent: the flush deadline has passed");
    return limit_ms > 0 ? std::min(limit_ms, static_cast<long>(left.count())) : static_cast<long>(left.count());
}

// A curl failure as a transport error whose message carries neither the SDK key nor the query string.
[[noreturn]] void ThrowTransportFailure(CURLcode rc, const char* errbuf, const std::string& sdk_key) {
    std::string message = std::string("HTTP request failed: ") + curl_easy_strerror(rc);
    if (errbuf[0] != '\0') message += std::string(": ") + errbuf;
    throw HttpError(HttpError::Kind::kTransport, ScrubKey(ScrubQuery(message), sdk_key));
}

}  // namespace

long HttpClient::Perform(const std::string& url, const std::string* body, const Headers& extra,
                         size_t (*write_fn)(char*, size_t, size_t, void*), void* write_data, long low_speed_seconds,
                         const std::function<bool()>* stop, bool compressed, void** handle_out) const {
    const Settings& s = *settings_;
    Easy easy;
    if (easy.handle == nullptr) throw HttpError(HttpError::Kind::kTransport, "could not create a curl handle");
    CURL* h = easy.handle;
    if (handle_out != nullptr) *handle_out = h;

    AddHeaderLines(easy, RequestHeaders(s.hook, s.logger, s.sdk_key, extra));

    char errbuf[CURL_ERROR_SIZE] = {0};
    SetUrl(h, url);
    curl_easy_setopt(h, CURLOPT_SHARE, Shared().handle);
    curl_easy_setopt(h, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(h, CURLOPT_HTTPHEADER, easy.headers);
    curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT_MS, s.connect_timeout_ms);
    curl_easy_setopt(h, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(h, CURLOPT_LOW_SPEED_TIME, low_speed_seconds);
    if (compressed) curl_easy_setopt(h, CURLOPT_ACCEPT_ENCODING, "");
    // A redirect on a POST would be followed as a GET (301/302/303) and its 200 taken for a delivery of the body,
    // so a request with a body is never redirected: the 3xx is returned and the caller treats it as a failure.
    // With public key pins configured, no request is redirected either: libcurl picks the pins once, for the
    // first URL, so an unpinned host could redirect to a pinned one and the connection there would skip its pins.
    if (body == nullptr && s.tls.pinned_public_keys.empty()) {
        curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(h, CURLOPT_MAXREDIRS, 10L);
    }
    RestrictProtocols(h, url);
    curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, write_fn);
    curl_easy_setopt(h, CURLOPT_WRITEDATA, write_data);
    curl_easy_setopt(h, CURLOPT_ERRORBUFFER, errbuf);
    AbortFlags flags{abort_.get(), stop};
    if (flags.flag || flags.check) {
        if (flags.Requested())
            throw HttpError(HttpError::Kind::kTransport, "HTTP request aborted: the SDK is stopping");
        curl_easy_setopt(h, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(h, CURLOPT_XFERINFOFUNCTION, AbortRequested);
        curl_easy_setopt(h, CURLOPT_XFERINFODATA, &flags);
    }
    // The low-speed guard does not stop a server that keeps sending slowly, so an ordinary request also has an
    // overall limit. The streaming connection (handle_out set) is meant to stay open and has none.
    const long timeout_ms = TimeoutWithinDeadline(handle_out == nullptr ? s.overall_timeout_ms : 0);
    if (timeout_ms > 0) curl_easy_setopt(h, CURLOPT_TIMEOUT_MS, timeout_ms);
    if (body != nullptr) SetPostBody(h, *body);
    if (s.proxy) ApplyProxy(easy, *s.proxy);
    ApplyTls(h, s.tls, url);

    const std::int64_t start = NowMs();
    const CURLcode rc = curl_easy_perform(h);
    if (rc != CURLE_OK) ThrowTransportFailure(rc, errbuf, s.sdk_key);
    long status = 0;
    curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &status);
    if (observer_) {
        const std::int64_t end = NowMs();
        observer_(status, end - start, end);
    }
    return status;
}

std::string PercentEncode(std::string_view text) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
            c == '_' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 0x0F]);
        }
    }
    return out;
}

std::string BuildUrl(std::string_view base, std::string_view path, const Query& query) {
    if (base.rfind("http://", 0) != 0 && base.rfind("https://", 0) != 0) {
        throw HttpError(HttpError::Kind::kConfig, "invalid base URL: expected an http(s) URL");
    }
    if (base.find_first_of("?#") != std::string_view::npos ||
        std::any_of(base.begin(), base.end(), [](unsigned char c) { return c <= 32 || c == 127; })) {
        throw HttpError(HttpError::Kind::kConfig,
                        "invalid base URL: query strings, fragments and control characters are not allowed");
    }
    const auto authority_start = base.find("://") + 3;
    const auto authority = base.substr(authority_start, base.find('/', authority_start) - authority_start);
    if (authority.empty() || authority.find('@') != std::string_view::npos) {
        throw HttpError(HttpError::Kind::kConfig,
                        "invalid base URL: a host is required and embedded credentials are not allowed");
    }
    while (!base.empty() && base.back() == '/') base.remove_suffix(1);
    std::string url(base);
    std::size_t start = 0;
    while (true) {
        const std::size_t slash = path.find('/', start);
        url += '/';
        url +=
            PercentEncode(path.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start));
        if (slash == std::string_view::npos) break;
        start = slash + 1;
    }
    for (std::size_t i = 0; i < query.size(); ++i) {
        url += i == 0 ? '?' : '&';
        url += PercentEncode(query[i].first) + '=' + PercentEncode(query[i].second);
    }
    return url;
}

std::string ScrubKey(std::string_view text, std::string_view sdk_key) {
    std::string out(text);
    if (sdk_key.empty()) return out;
    const std::string masked = MaskKey(sdk_key);
    for (std::size_t pos = out.find(sdk_key); pos != std::string::npos; pos = out.find(sdk_key, pos + masked.size())) {
        out.replace(pos, sdk_key.size(), masked);
    }
    return out;
}

std::string ScrubQuery(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    bool skipping = false;
    for (char c : text) {
        if (c == '?') {
            skipping = true;
            out += "?<redacted>";
        } else if (skipping && (std::isspace(static_cast<unsigned char>(c)) || c == ')')) {
            skipping = false;
            out.push_back(c);
        } else if (!skipping) {
            out.push_back(c);
        }
    }
    return out;
}

}  // namespace split::runtime
