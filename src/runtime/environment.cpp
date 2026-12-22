#include "runtime/environment.hpp"

#include <curl/curl.h>

#include <cstdlib>
#include <fstream>
#include <map>
#include <thread>

#include "split/version.hpp"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/utsname.h>
#include <unistd.h>
#endif
#if defined(__APPLE__)
#include <sys/sysctl.h>
#endif
#if defined(__GLIBC__)
#include <gnu/libc-version.h>
#endif

namespace split::runtime {

const char* GetEnv(const char* name) {
#ifdef _MSC_VER
    char* raw = nullptr;
    size_t size = 0;
    if (_dupenv_s(&raw, &size, name) != 0 || raw == nullptr) return nullptr;
    static thread_local std::map<std::string, std::string> copies;
    auto& copy = copies[name];
    copy = raw;
    std::free(raw);
    return copy.c_str();
#else
    return std::getenv(name);
#endif
}

namespace {

// `value` in double quotes when it has a space, so the line stays one key=value list.
std::string Quoted(const std::string& value) {
    if (value.find_first_of(" \t\"") == std::string::npos && !value.empty()) return value;
    std::string out = "\"";
    for (const char c : value) {
        if (c == '"' || c == '\\') out.push_back('\\');
        out.push_back(c);
    }
    out.push_back('"');
    return out;
}

void Add(std::string& out, const char* key, const std::string& value) {
    if (!out.empty()) out.push_back(' ');
    out += key;
    out.push_back('=');
    out += Quoted(value);
}

std::string Ms(Millis value) { return std::to_string(value.count()) + "ms"; }

const char* YesNo(bool value) { return value ? "yes" : "no"; }

#if defined(__linux__)
// PRETTY_NAME from /etc/os-release ("Ubuntu 24.04.1 LTS"), or empty.
std::string LinuxDistribution() {
    std::ifstream in("/etc/os-release");
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind("PRETTY_NAME=", 0) != 0) continue;
        std::string value = line.substr(12);
        if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') && value.back() == value.front()) {
            value = value.substr(1, value.size() - 2);
        }
        return value;
    }
    return "";
}
#endif

std::string OperatingSystem() {
#if defined(_WIN32)
    // GetVersionEx reports the version the manifest asks for; RtlGetVersion reports the real one.
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW info{};
    info.dwOSVersionInfoSize = sizeof(info);
    if (const HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll")) {
        const auto fn =
            reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(::GetProcAddress(ntdll, "RtlGetVersion")));
        if (fn != nullptr && fn(&info) == 0) {
            return "Windows " + std::to_string(info.dwMajorVersion) + "." + std::to_string(info.dwMinorVersion) + "." +
                   std::to_string(info.dwBuildNumber);
        }
    }
    return "Windows";
#else
    struct utsname name{};
    if (::uname(&name) != 0) return "unknown";
    std::string out = std::string(name.sysname) + " " + name.release;
#if defined(__linux__)
    const std::string distribution = LinuxDistribution();
    if (!distribution.empty()) out += " (" + distribution + ")";
#elif defined(__APPLE__)
    char product[64] = {};
    std::size_t size = sizeof(product) - 1;
    if (::sysctlbyname("kern.osproductversion", product, &size, nullptr, 0) == 0 && product[0] != '\0') {
        out += " (macOS " + std::string(product) + ")";
    }
#endif
    return out;
#endif
}

std::string Architecture() {
#if defined(_WIN32)
#if defined(_M_ARM64)
    return "arm64";
#elif defined(_M_X64)
    return "x86_64";
#elif defined(_M_IX86)
    return "x86";
#else
    return "unknown";
#endif
#else
    struct utsname name{};
    if (::uname(&name) != 0) return "unknown";
    return name.machine;
#endif
}

std::string Compiler() {
#if defined(__clang__)
    return std::string("Clang ") + __clang_version__;
#elif defined(__GNUC__)
    return "GCC " + std::to_string(__GNUC__) + "." + std::to_string(__GNUC_MINOR__) + "." +
           std::to_string(__GNUC_PATCHLEVEL__);
#elif defined(_MSC_VER)
    return "MSVC " + std::to_string(_MSC_FULL_VER);
#else
    return "unknown";
#endif
}

std::string StandardLibrary() {
#if defined(_LIBCPP_VERSION)
    return "libc++ " + std::to_string(_LIBCPP_VERSION);
#elif defined(__GLIBCXX__)
    return "libstdc++ " + std::to_string(__GLIBCXX__);
#elif defined(_MSVC_STL_VERSION)
    return "MSVC STL " + std::to_string(_MSVC_STL_VERSION);
#else
    return "unknown";
#endif
}

std::string CLibrary() {
#if defined(__GLIBC__)
    return std::string("glibc ") + ::gnu_get_libc_version();
#elif defined(__APPLE__)
    return "libSystem";
#elif defined(_WIN32)
    return "UCRT";
#elif defined(__linux__)
    return "musl or other";
#else
    return "unknown";
#endif
}

long ProcessId() {
#if defined(_WIN32)
    return static_cast<long>(::GetCurrentProcessId());
#else
    return static_cast<long>(::getpid());
#endif
}

const char* ImpressionsModeName(core::ImpressionsMode mode) {
    switch (mode) {
        case core::ImpressionsMode::kOptimized: return "optimized";
        case core::ImpressionsMode::kDebug: return "debug";
        case core::ImpressionsMode::kNone: break;
    }
    return "none";
}

const char* ConsentName(Consent consent) {
    switch (consent) {
        case Consent::kGranted: return "granted";
        case Consent::kDeclined: return "declined";
        case Consent::kUnknown: break;
    }
    return "unknown";
}

}  // namespace

std::string MaskSdkKey(const std::string& sdk_key) {
    if (sdk_key.size() < 8) return "...";
    return "..." + sdk_key.substr(sdk_key.size() - 4);
}

std::string RedactUrlCredentials(const std::string& url) {
    const auto scheme = url.find("://");
    const std::size_t start = scheme == std::string::npos ? 0 : scheme + 3;
    const auto end = url.find_first_of("/?#", start);
    const auto at = url.rfind('@', end == std::string::npos ? std::string::npos : end);
    if (at == std::string::npos || at < start) return url;
    return url.substr(0, start) + "***" + url.substr(at);
}

std::string DescribeEnvironment() {
    std::string out;
    Add(out, "os", OperatingSystem());
    Add(out, "arch", Architecture());
    Add(out, "cpus", std::to_string(std::thread::hardware_concurrency()));
    Add(out, "pid", std::to_string(ProcessId()));
    Add(out, "compiler", Compiler());
    Add(out, "cxx", std::to_string(__cplusplus));
    Add(out, "stdlib", StandardLibrary());
    Add(out, "libc", CLibrary());
    const curl_version_info_data* curl = curl_version_info(CURLVERSION_NOW);
    Add(out, "curl", curl != nullptr && curl->version != nullptr ? curl->version : "unknown");
    Add(out, "tls", curl != nullptr && curl->ssl_version != nullptr ? curl->ssl_version : "none");
    Add(out, "zlib", curl != nullptr && curl->libz_version != nullptr ? curl->libz_version : "none");
#if defined(NDEBUG)
    Add(out, "build", "release");
#else
    Add(out, "build", "debug");
#endif
    return out;
}

std::string DescribeConfig(const RuntimeConfig& config) {
    std::string out;
    Add(out, "sdk", config.sdk_version);
    Add(out, "commons", CommonsVersion());
    Add(out, "sdk_key", MaskSdkKey(config.sdk_key));
    Add(out, "sync", YesNo(config.sync_enabled));
    Add(out, "streaming", YesNo(config.streaming_enabled));
    Add(out, "retry", YesNo(config.retry_enabled));
    Add(out, "features_refresh", Ms(config.features_refresh_rate));
    Add(out, "segments_refresh", Ms(config.segments_refresh_rate));
    Add(out, "connect_timeout", Ms(config.connect_timeout));
    Add(out, "read_timeout", Ms(config.read_timeout));
    if (config.request_timeout) Add(out, "request_timeout", Ms(*config.request_timeout));
    Add(out, "impressions_mode", ImpressionsModeName(config.impressions_mode));
    Add(out, "impressions_refresh", Ms(config.impressions_refresh_rate));
    Add(out, "impressions_queue", std::to_string(config.impressions_queue_size));
    Add(out, "events_push", Ms(config.events_push_rate));
    Add(out, "events_queue", std::to_string(config.events_queue_size));
    Add(out, "flush_timeout", Ms(config.flush_timeout));
    Add(out, "labels", YesNo(config.labels_enabled));
    Add(out, "ip_addresses", YesNo(config.ip_addresses_enabled));
    Add(out, "consent", ConsentName(config.consent));
    std::string sets;
    for (const auto& set : config.flag_sets_filter) sets += (sets.empty() ? "" : ",") + set;
    Add(out, "flag_sets", sets.empty() ? "none" : sets);
    const ServiceUrls defaults;
    // A custom endpoint (a gateway, say) can carry credentials or a token anywhere after the host: only the scheme and
    // host (with port) are written, and "/..." when anything follows them.
    const auto origin = [](const std::string& value) {
        const std::string redacted = RedactUrlCredentials(value);
        const auto scheme = redacted.find("://");
        const auto rest = redacted.find_first_of("/?#", scheme == std::string::npos ? 0 : scheme + 3);
        return rest == std::string::npos ? redacted : redacted.substr(0, rest) + "/...";
    };
    const auto url = [&origin](const std::string& value, const std::string& default_value) {
        return value == default_value ? std::string("default") : origin(value);
    };
    Add(out, "sdk_url", url(config.urls.sdk, defaults.sdk));
    Add(out, "events_url", url(config.urls.events, defaults.events));
    Add(out, "auth_url", url(config.urls.auth, defaults.auth));
    Add(out, "streaming_url", url(config.urls.streaming, defaults.streaming));
    Add(out, "telemetry_url", url(config.urls.telemetry, defaults.telemetry));
    Add(out, "proxy", config.proxy ? origin(config.proxy->url) : "none");
    if (config.proxy) Add(out, "proxy_auth", YesNo(config.proxy->basic_auth.has_value()));
    Add(out, "tls_ca", config.tls.ca_pem ? "custom" : "system");
    Add(out, "tls_client_cert", YesNo(config.tls.client_identity_pem.has_value()));
    Add(out, "tls_pins", std::to_string(config.tls.pinned_public_keys.size()));
    Add(out, "header_hook", YesNo(static_cast<bool>(config.header_hook)));
    Add(out, "impression_listener", YesNo(config.telemetry_init.impression_listener));
    if (config.cache) {
        Add(out, "cache", "on");
        Add(out, "cache_expiration", std::to_string(config.cache->expiration.count()) + "h");
        Add(out, "cache_clear_on_init", YesNo(config.cache->clear_on_init));
    } else {
        Add(out, "cache", "off");
    }
    if (config.max_response_bytes) Add(out, "max_response_bytes", std::to_string(*config.max_response_bytes));
    return out;
}

}  // namespace split::runtime
