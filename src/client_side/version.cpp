#include "split/version.hpp"

// Set from versions/client_side (see CMakeLists.txt); no fallback value, as in src/version.cpp.
#ifndef SPLIT_CLIENT_SIDE_VERSION_STRING
#error "SPLIT_CLIENT_SIDE_VERSION_STRING must be defined by the build (versions/client_side)"
#endif

namespace split {

const char* ClientSideSdkVersion() noexcept { return "cpp_st-" SPLIT_CLIENT_SIDE_VERSION_STRING; }

const char* ClientSideVersion() noexcept { return SPLIT_CLIENT_SIDE_VERSION_STRING; }

}  // namespace split
