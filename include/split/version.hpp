#ifndef SPLIT_VERSION_HPP
#define SPLIT_VERSION_HPP

namespace split {

// Reported with telemetry once the SDK talks to Harness. Kept here so the
// scaffold has a real symbol to compile and link before any behaviour lands.
const char* version() noexcept;

}  // namespace split

#endif
