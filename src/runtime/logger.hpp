#ifndef SPLIT_RUNTIME_LOGGER_HPP_
#define SPLIT_RUNTIME_LOGGER_HPP_

#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace split::runtime {

// Log sink for the I/O layer, the counterpart of Rust's `tracing` calls. The public SDK adapts
// the caller's logger to this. Without a sink, messages are dropped.
enum class LogLevel { kDebug, kInfo, kWarning, kError };

using LogSink = std::function<void(LogLevel, const std::string&)>;

class Logger {
public:
    Logger() = default;
    explicit Logger(LogSink sink) : sink_(std::make_shared<LogSink>(std::move(sink))) {}

    // The sink is the application's: an exception from it is dropped, as one from an event handler is, so a log line
    // written on an SDK thread cannot end the process.
    void Log(LogLevel level, const std::string& message) const noexcept {
        if (!sink_ || !*sink_) return;
        try {
            (*sink_)(level, message);
        } catch (...) {
        }
    }
    void Debug(const std::string& m) const { Log(LogLevel::kDebug, m); }
    void Info(const std::string& m) const { Log(LogLevel::kInfo, m); }
    void Warning(const std::string& m) const { Log(LogLevel::kWarning, m); }
    void Error(const std::string& m) const { Log(LogLevel::kError, m); }

private:
    std::shared_ptr<const LogSink> sink_;
};

}  // namespace split::runtime

#endif
