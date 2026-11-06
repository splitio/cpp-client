# Building the SDK for devices

This describes the lean build intended for set-top boxes, modems and gateways. It has been
exercised only in Linux containers (see "What has been checked"). It has not been built with an
RDK or EntOS toolchain, because no such toolchain or sysroot has been supplied.

## Minimal profile

```sh
cmake -S . -B build-device -G Ninja \
  -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_CXX_STANDARD=20 \
  -DSPLIT_DEVICE_PROFILE=ON
cmake --build build-device --target split_sdk
cmake --install build-device --prefix /opt/split-sdk
```

`SPLIT_DEVICE_PROFILE=ON` turns the Redis consumer off, so neither hiredis nor OpenSSL is needed. What remains:

- libcurl 7.68 or newer and zlib from the target sysroot (system copies, linked dynamically).
- nlohmann/json (header-only, compiled in) and PCRE2 (used from the sysroot if `find_package` finds it, otherwise downloaded and linked statically).
- The OpenFeature provider is separate: add `-DSPLIT_OPENFEATURE=ON` only if you need it. It adds Abseil and the OpenFeature C++ SDK.

Related options: `SPLIT_BUILD_TESTS` (default ON for native builds, OFF when cross-compiling), `SPLIT_FETCH_DEPENDENCIES=OFF` to forbid downloads (every dependency must then be in the sysroot), `BUILD_SHARED_LIBS` for a shared library.

## Cross-compiling

`cmake/toolchains/cross-gcc-example.cmake` is a template toolchain file. Copy it, point it at your compiler triple and sysroot, then:

```sh
SPLIT_TARGET_TRIPLE=aarch64-rdk-linux-gnu SPLIT_SYSROOT=/path/to/sysroot \
cmake -S . -B build-device -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=$PWD/cmake/toolchains/cross-gcc-example.cmake \
  -DSPLIT_DEVICE_PROFILE=ON -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_CXX_STANDARD=20
```

Tests are not built when cross-compiling. Run the unit tests and conformance suite on a host build of the same commit, and smoke-test the cross-built library on the device itself.

## Choosing the mode on a device

A device must use `split::ClientSideFactory` (or the bound `split::client::Client`) with a **client-side SDK key**. A server-side key must never be placed on a device. See README for the details and limits (`device_max_response_bytes`, queue sizes, polling-only updates, no restart persistence).

## What has been checked

The numbers come from `tools/device-check.sh` (see that script for exact commands): configure, build, unit tests and conformance in GCC 11 and GCC 13 containers with `-DSPLIT_DEVICE_PROFILE=ON -DCMAKE_CXX_STANDARD=20`, plus library size. Results of the latest run are recorded in `docs/device-check-results.md`; peak memory of a running device has not been measured.
Nothing here is evidence for a specific RDK or EntOS image.
