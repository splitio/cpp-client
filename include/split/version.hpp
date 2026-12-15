#ifndef SPLIT_VERSION_HPP_
#define SPLIT_VERSION_HPP_

namespace split {

// The SDK release number, "<major>.<minor>.<patch>". It comes from the CMake project VERSION, which
// is the only place it is written down.
const char* Version() noexcept;

// What each flavor reports as its SDK version: in the `SplitSDKVersion` header, in telemetry, in
// Redis metadata and to impression listeners. The form is "<language>_<flavor>-<version>", like the
// Dart SDK's `dart_st-x.y.z` and `dart_mt-x.y.z`.
//
// Client-side flavor: "cpp_st-<version>".
const char* ClientSideSdkVersion() noexcept;
// Server-side flavor (and the Redis consumer and localhost modes): "cpp_mt-<version>".
const char* ServerSideSdkVersion() noexcept;

}  // namespace split

#endif
