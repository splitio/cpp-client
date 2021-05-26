#ifndef SPLITIO_FOUNDATION_LOGGING_OPTS
#define SPLITIO_FOUNDATION_LOGGING_OPTS

#include <string>

namespace splitio {
namespace foundation {
namespace logging {

enum class LogLevel
{
    Critical,
    Error,
    Warning,
    Info,
    Debug,
    Trace
};

struct Options
{
    LogLevel level;
    std::string filename;
};

} // namespace logging
} // namespace foundation
} // namespace splitio


#endif
