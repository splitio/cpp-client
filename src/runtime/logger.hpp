#ifndef SPLIT_RUNTIME_LOGGER_HPP_
#define SPLIT_RUNTIME_LOGGER_HPP_

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace split::runtime {

// Log sink for the I/O layer, the counterpart of Rust's `tracing` calls. The public SDK adapts the caller's logger
// (or stderr) to this; see sdk/logging.hpp. Without a sink, messages are dropped.
enum class LogLevel { kDebug, kInfo, kWarning, kError };

// One line as the SDK writes it: `component` names the part of the SDK ("sync:streaming", "factory"; may be empty)
// and `code` is reserved for a message catalog number (always 0 for now; see split::LogRecord::code).
struct LogLine {
    LogLevel level;
    const char* component;
    int code;
    const std::string& message;
};

// Receives whole lines with their metadata.
using LineSink = std::function<void(const LogLine&)>;
// Receives the text only: "component: message" when the line names a component. Tests use this form.
using LogSink = std::function<void(LogLevel, const std::string&)>;

// "component: message", or the message alone when the component is empty.
inline std::string LineText(const LogLine& line) {
    if (line.component == nullptr || *line.component == '\0') return line.message;
    return std::string(line.component) + ": " + line.message;
}

class Logger {
public:
    Logger() = default;
    // Every level is passed to `sink`.
    explicit Logger(LogSink sink)
        : Logger(sink ? LineSink([sink = std::move(sink)](const LogLine& line) { sink(line.level, LineText(line)); })
                      : LineSink{},
                 LogLevel::kDebug) {}
    // Levels below `threshold` are dropped before they reach `sink`; no threshold drops every line until
    // SetThreshold gives one.
    Logger(LineSink sink, std::optional<LogLevel> threshold)
        : threshold_(std::make_shared<std::atomic<int>>(Encode(threshold))) {
        if (sink) sink_ = std::make_shared<const LineSink>(std::move(sink));
    }
    // Logging off: Enabled() is false for every level.
    static Logger Off() { return Logger(); }

    // Whether a line at `level` would be written. Check it before building an expensive message:
    //
    //     if (logger_.Enabled(LogLevel::kDebug)) logger_.Debug("sync", "since=" + ... );
    bool Enabled(LogLevel level) const noexcept {
        return sink_ != nullptr && static_cast<int>(level) >= threshold_->load(std::memory_order_relaxed);
    }

    // Changes the threshold of this logger and of every copy made from it (WithComponent included), so one call
    // changes the level of a whole factory while it runs. No threshold turns logging off. A logger without a sink
    // stays silent whatever the threshold.
    void SetThreshold(std::optional<LogLevel> threshold) const noexcept {
        threshold_->store(Encode(threshold), std::memory_order_relaxed);
    }
    std::optional<LogLevel> threshold() const noexcept {
        const int value = threshold_->load(std::memory_order_relaxed);
        if (value >= kOff) return std::nullopt;
        return static_cast<LogLevel>(value);
    }

    // The sink is the application's: an exception from it is dropped, as one from an event handler is, so a log line
    // written on an SDK thread cannot end the process.
    void Log(LogLevel level, const char* component, int code, const std::string& message) const noexcept {
        if (!Enabled(level)) return;
        try {
            (*sink_)(LogLine{level, component, code, message});
        } catch (...) {
        }
    }
    void Log(LogLevel level, const std::string& message) const noexcept { Log(level, component_, 0, message); }

    // The same sink and threshold, with `component` on every line that does not name its own. Each part of the SDK
    // logs through one of these ("sync", "sync:streaming", "http", ...), so every line says where it came from.
    // `component` must outlive the logger: pass a string literal.
    Logger WithComponent(const char* component) const {
        Logger copy = *this;
        copy.component_ = component != nullptr ? component : "";
        return copy;
    }
    const char* component() const noexcept { return component_; }

    void Debug(const std::string& m) const noexcept { Log(LogLevel::kDebug, m); }
    void Info(const std::string& m) const noexcept { Log(LogLevel::kInfo, m); }
    void Warning(const std::string& m) const noexcept { Log(LogLevel::kWarning, m); }
    void Error(const std::string& m) const noexcept { Log(LogLevel::kError, m); }

    void Debug(const char* component, const std::string& m) const noexcept { Log(LogLevel::kDebug, component, 0, m); }
    void Info(const char* component, const std::string& m) const noexcept { Log(LogLevel::kInfo, component, 0, m); }
    void Warning(const char* component, const std::string& m) const noexcept {
        Log(LogLevel::kWarning, component, 0, m);
    }
    void Error(const char* component, const std::string& m) const noexcept { Log(LogLevel::kError, component, 0, m); }

private:
    static constexpr int kOff = static_cast<int>(LogLevel::kError) + 1;
    static int Encode(std::optional<LogLevel> threshold) noexcept {
        return threshold ? static_cast<int>(*threshold) : kOff;
    }

    std::shared_ptr<const LineSink> sink_;
    // Shared by every copy, so SetThreshold reaches all of them.
    std::shared_ptr<std::atomic<int>> threshold_ =
        std::make_shared<std::atomic<int>>(static_cast<int>(LogLevel::kDebug));
    const char* component_ = "";
};

}  // namespace split::runtime

#endif
