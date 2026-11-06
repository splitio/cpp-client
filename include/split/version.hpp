#ifndef SPLIT_VERSION_HPP_
#define SPLIT_VERSION_HPP_

namespace split {

// Reported with telemetry once the SDK talks to Harness. Kept here so the
// scaffold has a real symbol to compile and link before any behaviour lands.
const char* Version() noexcept;

}  // namespace split

#endif
