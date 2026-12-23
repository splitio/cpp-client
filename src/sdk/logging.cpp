#include "sdk/logging.hpp"

#include "runtime/environment.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <pthread.h>
#endif
#if defined(__linux__)
#include <sys/syscall.h>
#include <unistd.h>
#endif

#include "runtime/environment.hpp"
#include "runtime/fork.hpp"
#include "sdk/settings.hpp"

namespace split::detail {

namespace {

constexpr const char* kEnvironmentVariable = "SPLIT_LOG_LEVEL";

// Serializes stderr writes across every factory of the process, so lines from different threads never interleave.
std::mutex& StderrMutex() {
    static std::mutex m;
    return m;
}

// A child created by fork() has only the forking thread: a lock another thread held at that moment would stay held
// for ever and the child's first log line would wait on it. The lock is taken across the fork and released on both
// sides, as the factory registry's is.
void InstallForkHandlers() {
#ifndef _WIN32
    static const bool installed = [] {
        pthread_atfork([] { StderrMutex().lock(); }, [] { StderrMutex().unlock(); }, [] { StderrMutex().unlock(); });
        return true;
    }();
    (void)installed;
#endif
}

std::atomic<std::uint64_t>& FactoryCounter() {
    static std::atomic<std::uint64_t> counter{0};
    return counter;
}

LogLevel ToPublic(runtime::LogLevel level) {
    switch (level) {
        case runtime::LogLevel::kDebug: return LogLevel::kDebug;
        case runtime::LogLevel::kInfo: return LogLevel::kInfo;
        case runtime::LogLevel::kWarning: return LogLevel::kWarning;
        case runtime::LogLevel::kError: break;
    }
    return LogLevel::kError;
}

// UTC, millisecond precision: 2026-12-19T10:15:02.123Z.
void AppendTimestamp(std::string& out, std::chrono::system_clock::time_point time) {
    const auto since_epoch = time.time_since_epoch();
    const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(since_epoch);
    auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(since_epoch - seconds).count();
    if (millis < 0) millis = 0;
    const std::time_t t = static_cast<std::time_t>(seconds.count());
    std::tm utc{};
#if defined(_WIN32)
    gmtime_s(&utc, &t);
#else
    gmtime_r(&t, &utc);
#endif
    char buffer[32];
    const auto n =
        std::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", utc.tm_year + 1900, utc.tm_mon + 1,
                      utc.tm_mday, utc.tm_hour, utc.tm_min, utc.tm_sec, static_cast<int>(millis));
    if (n > 0) out.append(buffer, std::min(static_cast<std::size_t>(n), sizeof(buffer) - 1));
}

void AppendEscaped(std::string& out, const std::string& text) {
    for (const char c : text) {
        if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else {
            out.push_back(c);
        }
    }
}

void WriteToStderr(const LogRecord& record) {
    const std::string line = FormatLogLine(record);
    std::lock_guard<std::mutex> lock(StderrMutex());
    std::fwrite(line.data(), 1, line.size(), stderr);
    std::fflush(stderr);
}

struct Destination {
    LogHandler handler;
    Logger text;
    std::uint64_t factory_id;

    void operator()(const runtime::LogLine& line) const {
        if (text && !handler) {
            text(ToPublic(line.level), runtime::LineText(line));
            return;
        }
        LogRecord record;
        record.level = ToPublic(line.level);
        record.time = std::chrono::system_clock::now();
        record.component = line.component != nullptr ? line.component : "";
        record.code = line.code;
        record.message = line.message;
        record.factory_id = factory_id;
        record.thread_id = CurrentThreadId();
        if (handler) {
            handler(record);
        } else {
            WriteToStderr(record);
        }
    }
};

}  // namespace

std::optional<LogLevel> ParseLogLevel(const std::string& text) {
    std::string value;
    for (const char c : text) {
        if (!std::isspace(static_cast<unsigned char>(c))) {
            value.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    if (value == "debug") return LogLevel::kDebug;
    if (value == "info") return LogLevel::kInfo;
    if (value == "warn" || value == "warning") return LogLevel::kWarning;
    if (value == "error") return LogLevel::kError;
    if (value == "none" || value == "off") return LogLevel::kNone;
    return std::nullopt;
}

const char* LogLevelName(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::kDebug: return "DEBUG";
        case LogLevel::kInfo: return "INFO";
        case LogLevel::kWarning: return "WARN";
        case LogLevel::kError: return "ERROR";
        case LogLevel::kNone: break;
    }
    return "NONE";
}

namespace {

std::uint64_t QueryThreadId() noexcept {
#if defined(__linux__)
    return static_cast<std::uint64_t>(::syscall(SYS_gettid));
#elif defined(__APPLE__)
    std::uint64_t tid = 0;
    pthread_threadid_np(nullptr, &tid);
    return tid;
#elif defined(_WIN32)
    return static_cast<std::uint64_t>(::GetCurrentThreadId());
#else
    return static_cast<std::uint64_t>(std::hash<std::thread::id>{}(std::this_thread::get_id()));
#endif
}

}  // namespace

std::uint64_t CurrentThreadId() noexcept {
    // Cached per thread, and again after fork(): the child's only thread has its own id but the parent's cache.
    struct Cached {
        std::uint64_t fork_generation;
        std::uint64_t id;
    };
    thread_local Cached cached{runtime::ForkGeneration(), QueryThreadId()};
    const std::uint64_t generation = runtime::ForkGeneration();
    if (cached.fork_generation != generation) cached = Cached{generation, QueryThreadId()};
    return cached.id;
}

std::string FormatLogLine(const LogRecord& record) {
    std::string out;
    out.reserve(80 + record.component.size() + record.message.size());
    AppendTimestamp(out, record.time);
    out.push_back(' ');
    const std::string level = LogLevelName(record.level);
    out += level;
    out.append(level.size() < 5 ? 5 - level.size() : 0, ' ');
    out += " [split#" + std::to_string(record.factory_id) + "] [tid " + std::to_string(record.thread_id) + "] ";
    if (!record.component.empty()) {
        out += record.component;
        out += ": ";
    }
    AppendEscaped(out, record.message);
    out.push_back('\n');
    return out;
}

namespace {

// SPLIT_LOG_LEVEL when it holds a valid level, else the configured one; `invalid` receives an unrecognized value.
LogLevel EffectiveLevel(const CommonSettings& config, std::optional<std::string>* invalid) {
    if (const char* env = runtime::GetEnv(kEnvironmentVariable); env != nullptr && *env != '\0') {
        if (const auto parsed = ParseLogLevel(env)) return *parsed;
        if (invalid != nullptr) *invalid = env;
    }
    return config.log_level;
}

}  // namespace

StartupContext::StartupContext()
    : environment_(runtime::DescribeEnvironment()), fork_generation_(runtime::ForkGeneration()) {}

void StartupContext::SetConfiguration(std::string description) {
    std::lock_guard<std::mutex> lock(mutex_);
    configuration_ = std::move(description);
    configuration_set_.store(true, std::memory_order_release);
}

void StartupContext::MarkWritten() noexcept { written_.store(true, std::memory_order_release); }

std::optional<std::string> StartupContext::TakeOnce() {
    if (written_.load(std::memory_order_acquire)) return std::nullopt;
    // Inherited through fork(): another thread of the parent may have held mutex_, which then stays locked for ever.
    if (runtime::ForkGeneration() != fork_generation_) return std::nullopt;
    if (environment_written_.load(std::memory_order_acquire) && !configuration_set_.load(std::memory_order_acquire)) {
        return std::nullopt;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (written_.load(std::memory_order_acquire)) return std::nullopt;
    std::string parts;
    if (!environment_written_.load(std::memory_order_relaxed)) {
        parts = "Environment: " + environment_;
        environment_written_.store(true, std::memory_order_release);
    }
    if (!configuration_.empty()) {
        if (!parts.empty()) parts += ". ";
        parts += configuration_;
        written_.store(true, std::memory_order_release);
    }
    if (parts.empty()) return std::nullopt;
    return "Context for the messages that follow (written once; set the log level to info to log it at startup): " +
           parts;
}

runtime::Logger MakeLogger(const CommonSettings& config, std::shared_ptr<StartupContext> context) {
    InstallForkHandlers();
    const std::uint64_t factory_id = ++FactoryCounter();

    std::optional<std::string> invalid_environment;
    const LogLevel level = EffectiveLevel(config, &invalid_environment);

    // The sink exists even at kNone, so that Factory::SetLogLevel can turn logging on later.
    runtime::LineSink sink = Destination{config.log_handler, config.logger, factory_id};
    if (context && level <= LogLevel::kInfo) context->MarkWritten();  // the factory logs it at INFO itself
    if (context) {
        sink = [sink = std::move(sink), context = std::move(context)](const runtime::LogLine& line) {
            // Guarded on its own: a handler that throws on the context line must still get the line it precedes.
            try {
                if (const auto text = context->TakeOnce()) sink(runtime::LogLine{line.level, "factory", 0, *text});
            } catch (...) {
            }
            sink(line);
        };
    }
    runtime::Logger logger(std::move(sink), ThresholdFor(level));
    if (invalid_environment) {
        logger.Warning("config", std::string(kEnvironmentVariable) + " has an unrecognized value \"" +
                                     *invalid_environment +
                                     "\"; expected debug, info, warn, error or none. Using log level " +
                                     LogLevelName(level) + ".");
    }
    return logger;
}

std::optional<runtime::LogLevel> ThresholdFor(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::kDebug: return runtime::LogLevel::kDebug;
        case LogLevel::kInfo: return runtime::LogLevel::kInfo;
        case LogLevel::kWarning: return runtime::LogLevel::kWarning;
        case LogLevel::kError: return runtime::LogLevel::kError;
        case LogLevel::kNone: break;
    }
    return std::nullopt;
}

LogLevel LevelOf(std::optional<runtime::LogLevel> threshold) noexcept {
    return threshold ? ToPublic(*threshold) : LogLevel::kNone;
}

}  // namespace split::detail
