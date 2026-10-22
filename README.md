# Harness FME C++ SDK

Native C++ SDK for Harness Feature Management & Experimentation. It does not link the Rust SDK. The Rust code is the reference the implementation is translated from, and the conformance suite is the check.

The SDK is not usable yet. This repository currently builds an empty library and one test, so later work has a build to compile against.

## Platforms

Assumed, not confirmed by the ticket that asked for the SDK.

| OS | Compiler |
|---|---|
| Linux x86_64 | gcc 11 and clang 15, or newer |
| macOS arm64 | Apple clang from Xcode 15, or newer |
| Windows x86_64 | MSVC 2022 |

The language is C++17. The build is CMake 3.16 or newer.

Not targeted: Linux arm64, Windows on ARM, x86_64 musl, and compilers older than the ones above.

## Build

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

AddressSanitizer and UndefinedBehaviorSanitizer, which CI runs on Linux and macOS:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSPLIT_SANITIZER=address
cmake --build build
ctest --test-dir build --output-on-failure
```

`SPLIT_SANITIZER` also accepts `undefined` and `thread`. It is not supported with MSVC, so the Windows CI job runs without a sanitizer.

Apple's AddressSanitizer hangs at process startup on some macOS versions, including the machine this repository was first built on, so a local macOS sanitizer run is not a reliable check. The Linux run is the one that counts, and CI still builds the macOS job with the sanitizer enabled.

## Layout

```
include/split/    public headers
src/              library sources
tests/            the test binary
cmake/            the installed package config
```

## Licence

Apache 2.0. The licence file lands with the packaging work.
