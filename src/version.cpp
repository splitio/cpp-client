#include "split/version.hpp"

// Set from the CMake project VERSION (see CMakeLists.txt). There is deliberately no fallback value,
// so a build outside CMake fails here instead of reporting a made-up version.
#ifndef SPLIT_VERSION_STRING
#error "SPLIT_VERSION_STRING must be defined by the build (the CMake project VERSION)"
#endif

namespace split {

const char* Version() noexcept { return SPLIT_VERSION_STRING; }

const char* ClientSideSdkVersion() noexcept { return "cpp_st-" SPLIT_VERSION_STRING; }

const char* ServerSideSdkVersion() noexcept { return "cpp_mt-" SPLIT_VERSION_STRING; }

}  // namespace split
