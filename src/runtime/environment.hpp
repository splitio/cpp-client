#ifndef SPLIT_RUNTIME_ENVIRONMENT_HPP_
#define SPLIT_RUNTIME_ENVIRONMENT_HPP_

#include <string>

#include "runtime/config.hpp"

namespace split::runtime {

// What a support engineer needs to know about the process from one log line, written when a factory starts:
//
//     os=Linux 6.8.0-1012-aws (Ubuntu 24.04.1 LTS) arch=x86_64 cpus=8 pid=4242 compiler="GCC 13.2.0" cxx=201703
//     stdlib="libstdc++ 20240904" libc="glibc 2.39" curl=8.5.0 tls="OpenSSL/3.0.13" zlib=1.3 build=release
//
// No host name, IP address, user name or path: the OpenTelemetry resource attributes os.type, os.version and
// host.arch, and nothing that identifies a person or a machine.
std::string DescribeEnvironment();

// Read an environment variable. MSVC uses thread-local copies and frees the _dupenv_s allocation;
// other platforms use std::getenv. A returned pointer is valid until the next read of the same variable on this thread.
const char* GetEnv(const char* name);

// The effective configuration of a factory on one line, with secrets removed: the SDK key keeps only its last four
// characters, a proxy URL loses its user name and password, and certificates, keys and header values are reduced to
// whether they are set.
std::string DescribeConfig(const RuntimeConfig& config);

// "...abcd": the last four characters of `sdk_key`, or "..." alone when it is shorter than eight characters.
std::string MaskSdkKey(const std::string& sdk_key);

// `url` without the user name and password of its authority: "http://user:pw@proxy:3128" -> "http://***@proxy:3128".
std::string RedactUrlCredentials(const std::string& url);

}  // namespace split::runtime

#endif
