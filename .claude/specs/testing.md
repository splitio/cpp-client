# Testing and integration checks

Use `CONTRIBUTING.md` for the complete checklist. This file is the agent's quick validation map.

## Default build and tests

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSPLIT_WARNINGS_AS_ERRORS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure --no-tests=error
tools/format.sh --check
tools/check-code-quality.sh
```

The test binary accepts name filters such as `build/split_tests version`, `build/split_tests flavor`, and
`build/split_tests redis`.

For full conformance, set `SPLIT_CONFORMANCE_DIR` to the reference `rust-client/conformance` checkout and set
`SPLIT_REQUIRE_CONFORMANCE=ON`. CI supplies the pinned suite. A skipped conformance test is not full coverage.

## Change-specific checks

- **Core behavior:** unit tests plus the shared conformance suite. Do not change fixtures to make behavior pass.
- **HTTP/sync/streaming/readiness:** `tests/runtime_*_test.cpp` against `tests/mock_server.cpp`, including retry,
  timeout, and shutdown paths affected by the change.
- **Client-side keys:** first and additional keys, per-key readiness, membership updates, and rejected keys.
- **Redis/storage:** run `tools/redis-fixtures.sh`, source the generated env file, run `build/split_tests redis`, then
  stop fixtures with `tools/redis-fixtures.sh --stop DIR`. Required single-node, Sentinel, Cluster, and TLS fixtures must
  not be silently skipped.
- **CMake/package layout:** `tools/check-package-acceptance.sh archive` and the `split_package` CTest documented in
  `README.md`.
- **Commons compatibility:** `tools/check-version-compatibility.sh client_side` and
  `tools/check-version-compatibility.sh server_side`.
- **vcpkg/Conan metadata:** `cmake -DSOURCE_DIR="$PWD" -P cmake/check-packaging-versions.cmake`, plus the corresponding
  `vcpkg` or `conan` acceptance mode.
- **API/ABI:** `tools/check-abi.sh` on Linux with libabigail, plus explicit review and release notes.
- **Version/impression identity:** `build/split_tests version` and `build/split_tests flavor`. Verify the expected
  version in `SplitSDKVersion` and `ImpressionData::sdk_language_version`.
- **Documentation/examples:** build and run the changed example. Registry guide changes also use
  `split_vcpkg_registry_check_guide`.

## CI to request or verify

`cpp_client_ci` covers quality, Linux debug/compiler/sanitizer jobs, Redis, static/shared package installation, version
compatibility, and device profile size. `cpp_client_package` covers standalone archives, consumers, SBOM, and ABI without
publishing SDK packages. `cpp_client_rdk_dev` covers ARMv7/AArch64 cross-builds and consumers; use
`package_source=source` for a non-publishing run.

Do not require live staging credentials for normal validation. If an approved live check is necessary, use a protected
credential file outside the repository and never print or commit it. Report the exact commands/pipelines run and any
coverage not exercised.
