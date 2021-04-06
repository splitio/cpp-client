#ifndef SPLITIO_FOUNDATION_LOGGING
#define SPLITIO_FOUNDATION_LOGGING

#include <memory>

#include <splitio/foundation/logging/options.hpp>

// TODO(mredolatti): Move this definitions to an external configuration
#define SPLITIO_LOG_LEVEL_TRACE 0
#define SPLITIO_LOG_LEVEL_DEBUG 1
#define SPLITIO_LOG_LEVEL_INFO 2
#define SPLITIO_LOG_LEVEL_WARN 3
#define SPLITIO_LOG_LEVEL_ERROR 4
#define SPLITIO_LOG_LEVEL_CRITICAL 5
#define SPLITIO_LOG_LEVEL_OFF 6

#include <splitio/foundation/logging/logcfg.hpp>

#include <spdlog/spdlog.h>

namespace splitio {
namespace foundation {
namespace logging {

namespace detail {
    using SourceLocation = spdlog::source_loc;
} // namespace detail

class Logger
{
    public:

    using LoggerPointer = std::shared_ptr<spdlog::logger>;

    explicit Logger(const Options& options);
    Logger() = delete;
    ~Logger() = default;
    Logger(const Logger&) = default;
    Logger(Logger&&) noexcept = default;
    Logger& operator=(const Logger&) = default;
    Logger& operator=(Logger&&) noexcept = default;

    LoggerPointer& get();

    private:
    std::shared_ptr<spdlog::logger> logger_;
};

} // namespace logging
} // namespace foundation
} // namespace splitio

#define SPLITIO_LOGGER_CALL(logger, level, ...) (logger).get()->log( \
        splitio::foundation::logging::detail::SourceLocation{__FILE__, __LINE__, SPDLOG_FUNCTION}, \
        level, \
        __VA_ARGS__)

#if SPLITIO_LOG_LEVEL <= SPDLOG_LEVEL_TRACE
#define SPLITIO_LOG_TRACE(logger, ...) SPLITIO_LOGGER_CALL(logger, spdlog::level::trace, __VA_ARGS__)
#else
#define SPLITIO_LOG_TRACE(logger, ...) (void)0
#endif

#if SPLITIO_LOG_LEVEL <= SPDLOG_LEVEL_DEBUG
#define SPLITIO_LOG_DEBUG(logger, ...) SPLITIO_LOGGER_CALL(logger, spdlog::level::debug, __VA_ARGS__)
#else
#define SPLITIO_LOG_DEBUG(logger, ...) (void)0
#endif

#if SPLITIO_LOG_LEVEL <= SPDLOG_LEVEL_INFO
#define SPLITIO_LOG_INFO(logger, ...) SPLITIO_LOGGER_CALL(logger, spdlog::level::info, __VA_ARGS__)
#else
#define SPLITIO_LOG_INFO(logger, ...) (void)0
#endif

#if SPLITIO_LOG_LEVEL <= SPDLOG_LEVEL_WARN
#define SPLITIO_LOG_WARN(logger, ...) SPLITIO_LOGGER_CALL(logger, spdlog::level::warn, __VA_ARGS__)
#else
#define SPLITIO_LOG_WARN(logger, ...) (void)0
#endif

#if SPLITIO_LOG_LEVEL <= SPDLOG_LEVEL_ERROR
#define SPLITIO_LOG_ERROR(logger, ...) SPLITIO_LOGGER_CALL(logger, spdlog::level::err, __VA_ARGS__)
#else
#define SPLITIO_LOG_ERROR(logger, ...) (void)0
#endif

#if SPLITIO_LOG_LEVEL <= SPDLOG_LEVEL_CRITICAL
#define SPLITIO_LOG_CRITICAL(logger, ...) SPLITIO_LOGGER_CALL(logger, spdlog::level::critical, __VA_ARGS__)
#else
#define SPLITIO_LOG_CRITICAL(logger, ...) (void)0
#endif

#endif
