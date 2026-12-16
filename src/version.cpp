#include "split/version.hpp"

// Set from versions/commons (see CMakeLists.txt). There is deliberately no fallback value, so a build outside
// CMake fails here instead of reporting a made-up version. The commons library does not name a product: each
// product library builds its own SDK version string (src/server_side/version.cpp, src/client_side/version.cpp).
#ifndef SPLIT_COMMONS_VERSION_STRING
#error "SPLIT_COMMONS_VERSION_STRING must be defined by the build (versions/commons)"
#endif

namespace split {

const char* CommonsVersion() noexcept { return SPLIT_COMMONS_VERSION_STRING; }

const char* version() noexcept { return CommonsVersion(); }

}  // namespace split
