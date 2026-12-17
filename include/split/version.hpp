#ifndef SPLIT_VERSION_HPP_
#define SPLIT_VERSION_HPP_

namespace split {

// Each library has its own release number, "<major>.<minor>.<patch>", written in one place: its file in versions/.
//
// The shared core, `split::commons`.
const char* CommonsVersion() noexcept;
// Compatibility name retained for source and binary compatibility; prefer CommonsVersion().
const char* version() noexcept;
// The server-side product, `split::server_side`. Declared here, defined in that library only.
const char* ServerSideVersion() noexcept;
// The client-side product, `split::client_side`. Declared here, defined in that library only.
const char* ClientSideVersion() noexcept;

// What each flavor reports as its SDK version: in the `SplitSDKVersion` header, in telemetry, in Redis metadata and
// to impression listeners. The form is "<language>_<flavor>-<version>", like the Dart SDK's `dart_st-x.y.z` and
// `dart_mt-x.y.z`, where <version> is that flavor's own version.
//
// Client-side flavor: "cpp_st-<client-side version>".
const char* ClientSideSdkVersion() noexcept;
// Server-side flavor (and the Redis consumer and localhost modes): "cpp_mt-<server-side version>".
const char* ServerSideSdkVersion() noexcept;

}  // namespace split

#endif
