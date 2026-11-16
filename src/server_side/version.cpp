#include "split/version.hpp"

// Set from versions/server_side (see CMakeLists.txt); no fallback value, as in src/version.cpp.
#ifndef SPLIT_SERVER_SIDE_VERSION_STRING
#error "SPLIT_SERVER_SIDE_VERSION_STRING must be defined by the build (versions/server_side)"
#endif

namespace split {

const char* ServerSideSdkVersion() noexcept { return "cpp_mt-" SPLIT_SERVER_SIDE_VERSION_STRING; }

const char* ServerSideVersion() noexcept { return SPLIT_SERVER_SIDE_VERSION_STRING; }

}  // namespace split
