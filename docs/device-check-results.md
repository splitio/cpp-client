# Device profile check results

Output of `tools/device-check.sh` on 2 November 2026, at the commit that adds this file. The script
builds the lean device profile (`-DSPLIT_DEVICE_PROFILE=ON`, C++20, `MinSizeRel`, warnings as
errors, no Redis) in a fresh container, runs the unit tests and the conformance suite, and measures
library size.

| | GCC 11 | GCC 13 |
| --- | --- | --- |
| Image | `gcc:11` (Debian 11, GCC 11.5.0, libcurl 7.74.0) | `ubuntu:24.04` (GCC 13.3.0, libcurl 8.5.0) |
| Architecture | arm64, native | arm64, native |
| ctest | 3 of 3 pass | 3 of 3 pass |
| Unit tests | 226, 0 failed | 226, 0 failed |
| Conformance cases | 310,777 passed, 0 documented differences, 0 failed, 0 files skipped | same |
| Static library | 7,367,336 bytes; 7,145,600 stripped | 7,706,864 bytes; 7,356,856 stripped |
| Shared library, stripped | 1,702,680 bytes | 1,784,920 bytes |

## What this does not show

- Only arm64 containers were run for the numbers above. The CI device-size step also runs on x86-64 (runs #10 and #11,
  see qualification results) but its sizes were not recorded here. A run on the customer's real toolchain and C
  library (RDK or EntOS), have not been done.
- Peak memory and CPU of a running device sample were not measured here.
- Nothing here ran against the live service or a real client-side key.
- Sizes are for the library as built here, with the dependencies compiled in. A cross-built library
  for a device will differ.
