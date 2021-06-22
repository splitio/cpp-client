#ifndef SPLITIO_FOUNDATION_LOGGING
#define SPLITIO_FOUNDATION_LOGGING

#include <memory>

#include <splitio/foundation/logging/options.hpp>

/// \name   Log-level macro definitions
/// \{
#define SPLITIO_LOG_LEVEL_TRACE 0
#define SPLITIO_LOG_LEVEL_DEBUG 1
#define SPLITIO_LOG_LEVEL_INFO 2
#define SPLITIO_LOG_LEVEL_WARN 3
#define SPLITIO_LOG_LEVEL_ERROR 4
#define SPLITIO_LOG_LEVEL_CRITICAL 5
#define SPLITIO_LOG_LEVEL_OFF 6
/// \}

#include <splitio/foundation/logging/logcfg.hpp>

#include <spdlog/spdlog.h>
#include <spdlog/fmt/ostr.h>

namespace splitio {
namespace foundation {
namespace logging {

namespace detail {
    // TODO(mredolatti): See if we can declare one of our own, and drop the spdlog header.
    using SourceLocation = spdlog::source_loc;
} // namespace detail

/// \brief  Logger class that keeps a reference to the underlying implementation object.
class Logger
{
    public:

    using LoggerPointer = std::shared_ptr<spdlog::logger>;

    /// \brief  Construct a logger based on a set of options
    ///
    /// \param options Configuration options to setup the logger
    explicit Logger(const Options& options);


    /// \name Special functions
    /// \{
    Logger() = delete;
    ~Logger() = default;
    Logger(const Logger&) = default;
    Logger(Logger&&) noexcept = default;
    Logger& operator=(const Logger&) = default;
    Logger& operator=(Logger&&) noexcept = default;
    /// \}

    /// \brief get a reference to the underlying logger implementation
    ///
    /// \return shared_ptr to the underlying logger
    LoggerPointer& get() const;

    private:
    mutable LoggerPointer logger_;
};

} // namespace logging
} // namespace foundation
} // namespace splitio

/// \brief Main macro that forwards call to an actual logger
///
/// \param logger   Logger instance
/// \param level    Level enum value
/// \param ...      Variadic arguments forwarded to the logger
///
/// \return void
#define SPLITIO_LOGGER_CALL(logger, level, ...) (logger).get()->log( \
        splitio::foundation::logging::detail::SourceLocation{__FILE__, __LINE__, SPDLOG_FUNCTION}, \
        level, \
        __VA_ARGS__)

/// \name Logging macros for specific log levels
///
/// This macros are used to properly capture the file, #line and immediate function name
/// so that it's made available to the logging context.
///
/// \{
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
/// \}

#endif
