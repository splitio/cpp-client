# Example CMake toolchain file for cross-compiling the SDK for a device (for instance an RDK
# or EntOS image built with GCC 11). This is a template: it has not been run against any real
# RDK/EntOS SDK. Copy it, then set these environment variables or edit the values below:
#
#   SPLIT_TARGET_TRIPLE   e.g. aarch64-rdk-linux-gnu, arm-rdk-linux-gnueabi
#   SPLIT_SYSROOT         the target sysroot that holds libcurl, zlib (and PCRE2 if you want the
#                         system copy) with their headers
#
# Use: cmake -S . -B build-device -DCMAKE_TOOLCHAIN_FILE=my-toolchain.cmake \
#            -DSPLIT_DEVICE_PROFILE=ON -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_CXX_STANDARD=20

set(CMAKE_SYSTEM_NAME Linux)
if(DEFINED ENV{SPLIT_TARGET_ARCH})
    set(CMAKE_SYSTEM_PROCESSOR $ENV{SPLIT_TARGET_ARCH})
else()
    set(CMAKE_SYSTEM_PROCESSOR aarch64)
endif()

if(DEFINED ENV{SPLIT_TARGET_TRIPLE})
    set(_triple $ENV{SPLIT_TARGET_TRIPLE})
else()
    set(_triple aarch64-linux-gnu)
endif()

set(CMAKE_C_COMPILER   ${_triple}-gcc)
set(CMAKE_CXX_COMPILER ${_triple}-g++)

if(DEFINED ENV{SPLIT_SYSROOT})
    set(CMAKE_SYSROOT $ENV{SPLIT_SYSROOT})
    set(CMAKE_FIND_ROOT_PATH $ENV{SPLIT_SYSROOT})
endif()

# Programs come from the host; libraries, headers and packages only from the sysroot.
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# Some embedded libcs need libatomic for the 128-bit and 64-bit atomics some targets lack.
# Uncomment if linking reports undefined __atomic_* references.
# set(CMAKE_EXE_LINKER_FLAGS_INIT "-latomic")
# set(CMAKE_SHARED_LINKER_FLAGS_INIT "-latomic")
