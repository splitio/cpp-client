# Building the SDK for devices

This describes the lean build intended for set-top boxes, modems and gateways. It has been
exercised in Linux containers, including GCC 11 cross builds for 32-bit ARM and AArch64 that were run
under QEMU (see "What has been checked"). It has not been built with an RDK or EntOS toolchain, because
no such toolchain or sysroot has been supplied.

## Supported platforms and toolchains

What has been built and run, and what has not. This is evidence, not a support commitment.

| Target | Toolchain | Sysroot | Result |
| --- | --- | --- | --- |
| ARMv7-A hard-float (`arm-linux-gnueabihf`), glibc | GCC 11.4 cross, C++20, `MinSizeRel`, device profile | Ubuntu 22.04 multiarch (glibc 2.35, libstdc++ 3.4.30, libcurl 7.81, zlib 1.2.11) | Builds with warnings as errors; unit cases and conformance pass under `qemu-arm`; installed package consumed through `find_package` |
| AArch64 (`aarch64-linux-gnu`), glibc | same | same | same, under `qemu-aarch64` |
| x86_64 Linux, glibc | GCC 11 and 13, Clang 18 | native Ubuntu 22.04 and 24.04 | unit, conformance, installed package, sanitizers (`cpp_client_ci`) |
| arm64 Linux, glibc | GCC 11 and 13 | native containers | unit, conformance, `tools/device-check.sh` |

Not checked: real RDK or EntOS hardware or sysroot, musl, MIPS, 32-bit ARM soft-float (`gnueabi`), a libc older
than glibc 2.34, a compiler older than GCC 11, Windows, and any measurement of speed or memory on a device.
Three fork tests cannot run under qemu-user, which cannot fork a multithreaded process; they run natively in
`cpp_client_ci`.

Running on the target needs, at the versions above: `GLIBC_2.34`, plus `GLIBCXX_3.4.30` and `CXXABI_1.3.13`
unless libstdc++ is linked statically. A target whose libc or libstdc++ is older needs the SDK built against
that target's own sysroot instead of this one. To avoid a dependency on the target's libstdc++, link the
application with `-static-libstdc++ -static-libgcc`; the QEMU check does this too, and the program then needs only
`GLIBC_2.34` (libcurl, zlib, libm and libc stay dynamic).

To consume the SDK from your own project, install it and use `find_package`:

```sh
cmake --install build-device --prefix /opt/split-sdk
```

```cmake
find_package(split-client-side CONFIG REQUIRED)   # with CMAKE_PREFIX_PATH=/opt/split-sdk
target_link_libraries(my_app PRIVATE split::client_side)
```

`examples/device` is a standalone client-side consumer (it contacts the configured FME environment, so it has no
automatic test). The QEMU check built and ran the server-side `examples/offline` against the installed package.

## Minimal profile

```sh
cmake -S . -B build-device -G Ninja \
  -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_CXX_STANDARD=20 \
  -DSPLIT_DEVICE_PROFILE=ON
cmake --build build-device --target split_commons split_client_side
cmake --install build-device --prefix /opt/split-sdk
```

`SPLIT_DEVICE_PROFILE=ON` turns the Redis consumer off, so neither hiredis nor OpenSSL is needed. What remains:

- libcurl 7.68 or newer and zlib from the target sysroot (system copies, linked dynamically).
- nlohmann/json (header-only, compiled in) and PCRE2 (used from the sysroot if `find_package` finds it, otherwise downloaded and linked statically).
- The OpenFeature provider is built separately from [`split-openfeature-provider-cpp-client`](https://github.com/splitio/split-openfeature-provider-cpp-client).

Related options: `SPLIT_BUILD_TESTS` (default ON for native builds, OFF when cross-compiling), `SPLIT_FETCH_DEPENDENCIES=OFF` to forbid downloads (every dependency must then be in the sysroot), `BUILD_SHARED_LIBS` for a shared library.

## Cross-compiling

`cmake/toolchains/cross-gcc-example.cmake` is a template toolchain file. Copy it, point it at your compiler triple and sysroot, then:

```sh
SPLIT_TARGET_TRIPLE=aarch64-rdk-linux-gnu SPLIT_SYSROOT=/path/to/sysroot \
cmake -S . -B build-device -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=$PWD/cmake/toolchains/cross-gcc-example.cmake \
  -DSPLIT_DEVICE_PROFILE=ON -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_CXX_STANDARD=20
```

Tests are not built by default when cross-compiling. To run them without hardware, install QEMU user emulation
(`qemu-user`), set `SPLIT_EMULATOR=qemu-arm` (or `qemu-aarch64`), and add `-DSPLIT_BUILD_TESTS=ON`. With a Debian or
Ubuntu multiarch install, leave `SPLIT_SYSROOT` unset and install the target's cross g++ package plus `libstdc++6`,
`libgcc-s1`, `libcurl4-openssl-dev` and `zlib1g-dev` for the target architecture (for example `libstdc++6:armhf`). The
runtime libraries must be installed as packages, because the cross compiler keeps its own copies where QEMU does not
look. Run the unit cases one per process: the unit binary takes a name filter as its first argument. Emulation is not
hardware, so run the tests on the device itself for a real result.

## Choosing the mode on a device

A device must use `split::client_side::SplitFactory` with a **client-side SDK key**. A server-side key must never be placed on a device. See README for the details and limits (`device_max_response_bytes`, queue sizes, streaming with polling fallback, the optional `Config::set_device_cache` for restarts, several keys per factory). `Config::set_ip_addresses_enabled`, `machine_name` and `machine_ip` have no effect there: a client-side factory never sends a host name or IP address.

## What has been checked

The numbers come from `tools/device-check.sh` (see that script for exact commands): configure, build, unit tests and conformance in GCC 11 and GCC 13 containers with `-DSPLIT_DEVICE_PROFILE=ON -DCMAKE_CXX_STANDARD=20`, plus library size. Results of the latest run are recorded in `docs/device-check-results.md`; peak memory of a running device has not been measured.

The cross builds in "Supported platforms and toolchains" come from the Harness pipeline `cpp_client_rdk_dev` (run 8,
24 November 2026, commit `9f22260`; not yet part of `cpp_client_ci`): an Ubuntu 22.04 container with GCC 11.4, the
repo's toolchain template, the target libraries from the Ubuntu ports archive, and `qemu-user`. On ARMv7 hard-float the
`split_offline_sample` consumer is 1.57 MB as built and 0.88 MB stripped (2.87 MB and 1.63 MB with libstdc++ linked
statically); the static libraries as built are 6.4 MB (commons), 2.5 MB (server-side) and 0.9 MB (client-side).
Emulated runs say nothing about speed, memory or timing on a device.

Nothing here is evidence for a specific RDK or EntOS image.

## Footprint / size

The library is split into `split::commons` (shared evaluation, synchronization, streaming and recording),
`split::server_side` and `split::client_side`. A device links `split::client_side` only, which brings the commons;
localhost mode, consumer mode (Redis and storage wrappers), segment definitions and the Configs client are in
`split::server_side` and are not linked. The `split_link_client_only_symbols` test checks that none of those classes
is in a program that links only the client-side library. The saving in bytes was not measured in a Release build
(`tools/device-check.sh` prints the size of each library); the device profile additionally leaves out Redis, hiredis and
OpenSSL, which are part of the server-side library.

**Link for size.** The SDK's CMake does not add section flags itself, so ask for them in your own build:

- compile the SDK with `-ffunction-sections -fdata-sections` (for example
  `-DCMAKE_CXX_FLAGS="-ffunction-sections -fdata-sections"` together with `-DCMAKE_BUILD_TYPE=MinSizeRel`), and
- link your program with `-Wl,--gc-sections`, and strip it (`-s` or `strip`).

Without `-ffunction-sections` the linker can only keep or drop whole object files, so `--gc-sections` achieves little.
With a static library (the default) only the objects your program uses are pulled in. With a shared library
(`BUILD_SHARED_LIBS=ON`) the whole library is loaded, but the dependencies are linked into it and the file is stripped.
The effect of these flags on this SDK has not been measured; check it with your toolchain.

**Library size** (`tools/device-check.sh`, device profile, C++20, `MinSizeRel`, arm64 Linux containers, 2 November 2026;
full table in `docs/device-check-results.md`):

| | GCC 11.5 | GCC 13.3 |
| --- | --- | --- |
| Static library, as built | 7.4 MB | 7.7 MB |
| Static library, stripped | 7.1 MB | 7.4 MB |
| Shared library, stripped (dependencies linked in) | 1.7 MB | 1.8 MB |

A static library holds object files, so its size is not what ends up in your executable. The size of a linked
executable or of the `.so` on a real RDK/EntOS image, with `--gc-sections`, is **TBD**: no such toolchain has been
available, and no `size` or `ls -l` figure for a linked program was recorded.

**Memory** (`tools/footprint`, GCC 11.4, Ubuntu 22.04, arm64 Docker, device profile, `MinSizeRel`, streaming off,
no disk cache, synthetic flags of about 1.4 kB of JSON each; more in `docs/qualification-results.md`):

| Flags | Resident, ready | Peak | Live heap once synced |
| --- | --- | --- | --- |
| 100 | 13.0 MB (8.1 MB before the SDK) | 13.0 MB | not measured |
| 1,000 | 29.7 MB | 30.8 MB | 3.8 MB |
| 5,000 | 104.4 MB | 110.9 MB | 17.7 MB |

The SDK uses five threads once running. The peak happens during the first sync, which parses the whole response; the
steady state is about 3.5 kB per flag. These numbers come from synthetic flags and glibc on arm64 only; they say
nothing about the customer's real flags, an RDK/EntOS libc, or several keys per factory. See question 4 in
`docs/open-questions.md`.

To reproduce, build the device profile (above) with `-DSPLIT_BUILD_TESTS=OFF`, then on Linux run
`tools/footprint/run.sh build-device 100 1000 5000`. To measure a linked program, build your application with the flags
above and run `size` on it and `ls -l` on the stripped file, then record the numbers next to the table.
