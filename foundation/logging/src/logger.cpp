#include <splitio/foundation/logging/logging.hpp>

#include <memory>

#include <spdlog/sinks/stdout_color_sinks.h>

namespace splitio {
namespace foundation {
namespace logging {

Logger::LoggerPointer build_logger(const Options& options);

Logger::Logger(const Options& options) : // NOLINT(misc-unused-parameters)
    logger_{build_logger(options)}
{}

Logger::LoggerPointer& Logger::get() const
{
    return logger_;
}

spdlog::level::level_enum to_spdlog_level(LogLevel level)
{
    switch (level) {
        case LogLevel::Trace:       return spdlog::level::trace;
        case LogLevel::Debug:       return spdlog::level::debug;
        case LogLevel::Info:        return spdlog::level::info;
        case LogLevel::Warning:     return spdlog::level::warn;
        case LogLevel::Error:       return spdlog::level::err;
        case LogLevel::Critical:    return spdlog::level::critical;
    }

    // Default to error:
    return spdlog::level::err;
}

Logger::LoggerPointer build_logger(const Options& options)
{
    auto level{to_spdlog_level(options.level)};
    auto console_sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
    console_sink->set_level(level);
    console_sink->set_pattern("%^[splitio] [%L]%$ %T %s:%# (%!) %v");
    auto logger{std::make_shared<spdlog::logger>("splitio", console_sink)};
    logger->set_level(level);
    return logger;
}

class StaticLogShutDown
{
    public:
    StaticLogShutDown() = default;
    StaticLogShutDown(const StaticLogShutDown&) = delete;
    StaticLogShutDown(StaticLogShutDown&&) = delete;
    StaticLogShutDown& operator=(const StaticLogShutDown&) = delete;
    StaticLogShutDown& operator=(StaticLogShutDown&&) = delete;
    ~StaticLogShutDown() { spdlog::shutdown(); }
};

StaticLogShutDown shutdown_enforcer;

} // namespace logging
} // namespace foundation
} // namespace splitio
