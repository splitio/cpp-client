#ifndef SPLIT_SDK_LOGGING_HPP_
#define SPLIT_SDK_LOGGING_HPP_

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

#include "runtime/logger.hpp"
#include "split/types.hpp"

namespace split {
struct CommonSettings;
}  // namespace split

namespace split::detail {

// What a factory writes at startup at INFO: the environment and its configuration. When the level hides INFO lines,
// MakeLogger writes this context once, just before the factory's first line (a warning or an error, at that line's
// level), so that a problem report carries the platform and settings without a quiet run writing anything. The same
// holds when the level is lowered later with Factory::SetLogLevel: the first line written then carries it.
class StartupContext {
public:
    StartupContext();
    // The factory's configuration, once it is known (warnings about the settings come before it).
    void SetConfiguration(std::string description);
    // The factory wrote the environment and configuration itself, at INFO: the context is not written again.
    void MarkWritten() noexcept;
    // The context not yet written, or nullopt (always after MarkWritten). The environment comes with the first call;
    // the configuration with the first call after SetConfiguration, so that warnings written before the configuration
    // is known (about the settings themselves) do not use up the context without it. Always nullopt in a child
    // created by fork(): the lock may have been held by a thread the child does not have.
    std::optional<std::string> TakeOnce();

private:
    std::mutex mutex_;
    // Checked without the lock on every line: written_ once both parts are out; the other two between the parts.
    std::atomic<bool> written_{false};
    std::atomic<bool> environment_written_{false};
    std::atomic<bool> configuration_set_{false};
    std::string environment_;
    std::string configuration_;
    // runtime::ForkGeneration() when the context was made.
    std::uint64_t fork_generation_;
};

// The factory's logger: the application's LogHandler, else its Logger, else stderr; lines below the effective level
// are dropped. The effective level is SPLIT_LOG_LEVEL when that is set to a valid value, else `config.log_level`;
// an invalid SPLIT_LOG_LEVEL is reported as a warning. Each call takes the next factory id. With a `context`, the
// context is written once before the first line, unless the factory marks it written first. The level can change
// later through runtime::Logger::SetThreshold (Factory::SetLogLevel), even from kNone.
runtime::Logger MakeLogger(const CommonSettings& config, std::shared_ptr<StartupContext> context = nullptr);

// A public level as a runtime::Logger threshold (kNone is no threshold: logging off), and back.
std::optional<runtime::LogLevel> ThresholdFor(LogLevel level) noexcept;
LogLevel LevelOf(std::optional<runtime::LogLevel> threshold) noexcept;

// Parses a SPLIT_LOG_LEVEL value: debug, info, warn or warning, error, none or off; case and surrounding spaces are
// ignored. nullopt for anything else.
std::optional<LogLevel> ParseLogLevel(const std::string& text);

// The name a level is written with on stderr: DEBUG, INFO, WARN, ERROR or NONE.
const char* LogLevelName(LogLevel level) noexcept;

// The calling thread's operating system id (gettid on Linux, pthread_threadid_np on Apple platforms,
// GetCurrentThreadId on Windows).
std::uint64_t CurrentThreadId() noexcept;

// One stderr line, newline included:
//   2026-12-19T10:15:02.123Z WARN  [split#1] [tid 4242] sync:streaming: message
// Line breaks inside the message are written as "\n" so that each record stays on one line.
std::string FormatLogLine(const LogRecord& record);

}  // namespace split::detail

#endif
