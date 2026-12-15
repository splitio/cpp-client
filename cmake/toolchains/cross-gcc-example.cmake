# Example CMake toolchain file for cross-compiling the SDK for a device (for instance an RDK
# or EntOS image built with GCC 11).
#
# It has been used with Debian/Ubuntu cross compilers and a multiarch sysroot, and the result run under
# QEMU (see docs/building-for-devices.md, "What has been checked"). It has not been run against a real
# RDK/EntOS SDK: copy it and adjust it to yours.
#
# Environment variables (or edit the values below):
#
#   SPLIT_TARGET_TRIPLE   compiler prefix, e.g. arm-linux-gnueabihf, aarch64-linux-gnu,
#                         aarch64-rdk-linux-gnu. Default aarch64-linux-gnu.
#   SPLIT_TARGET_ARCH     CMAKE_SYSTEM_PROCESSOR, e.g. armv7l, aarch64. Default aarch64.
#   SPLIT_SYSROOT         a target sysroot that holds libcurl and zlib (and PCRE2 if you want the system
#                         copy) with their headers. Leave unset for a Debian/Ubuntu multiarch install
#                         (libcurl4-openssl-dev:<arch>, zlib1g-dev:<arch>), which the cross compiler
#                         finds under /usr/lib/<triple>.
#   SPLIT_EMULATOR        a program that runs target binaries on the build host, e.g. qemu-arm. It
#                         becomes CMAKE_CROSSCOMPILING_EMULATOR, so ctest runs the tests through it.
#
# Use: cmake -S . -B build-device -DCMAKE_TOOLCHAIN_FILE=my-toolchain.cmake \
#            -DSPLIT_DEVICE_PROFILE=ON -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_CXX_STANDARD=20
#
# GCC 11 warns about a parameter-passing ABI change on 32-bit ARM ("note: parameter passing for argument
# ... changed in GCC 7.1"). It is harmless for a build that uses one compiler throughout; add
# -DCMAKE_CXX_FLAGS=-Wno-psabi to silence it when you build with warnings as errors.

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

    # Programs come from the host; libraries, headers and packages only from the sysroot.
    set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
    set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
    set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
    set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
else()
    # No sysroot: the target libraries are installed into the host's own tree with a per-architecture
    # directory (Debian/Ubuntu multiarch), so look there as well as in the compiler's search path.
    set(CMAKE_LIBRARY_ARCHITECTURE ${_triple})
    set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
    set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY BOTH)
    set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE BOTH)
    set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)
endif()

if(DEFINED ENV{SPLIT_EMULATOR})
    set(CMAKE_CROSSCOMPILING_EMULATOR $ENV{SPLIT_EMULATOR})
endif()

# Some embedded libcs need libatomic for the 128-bit and 64-bit atomics some targets lack.
# Uncomment if linking reports undefined __atomic_* references.
# set(CMAKE_EXE_LINKER_FLAGS_INIT "-latomic")
# set(CMAKE_SHARED_LINKER_FLAGS_INIT "-latomic")
