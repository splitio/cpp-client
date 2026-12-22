# Contributing

Thank you for contributing to the Harness FME C++ SDK. This guide covers the open-source contribution workflow,
local build and integration checks, and the CI evidence expected for a change. Read `ARCHITECTURE.md` before changing
code. Agent-facing shortcuts to the same rules are in `.claude/`.

## Open-source workflow

1. **Discuss the change first.** Open a GitHub issue for a bug, feature, dependency change, or public API/ABI change.
   Small fixes do not need a long design discussion.
2. **Fork and branch.** Create a focused branch from `main`. Do not push directly to `main`, create release tags, or
   publish packages unless you are a release owner following `docs/release-process.md`.
3. **Make a small, testable change.** Keep runtime behavior changes, formatting, and mechanical moves in separate
   commits. Every behavior change needs a test in the same change.
4. **Run the relevant checks below.** A documentation-only change needs formatting and documentation validation, not a
   full runtime test matrix. A release needs the complete release evidence in `docs/release-process.md`.
5. **Open a pull request.** Explain the behavior change, tests run, remaining limitations, and any API/ABI or packaging
   impact. A maintainer reviews the change and handles merge and any later mirror synchronization.
6. **Keep the PR current.** Respond to review comments and keep required checks green. Do not force-push `main`, bypass
   review rules, or merge your own release tags.

Use `type: [FME-XXXX]: description` for Harness-ticketed work. For other contributions, use a short conventional-commit
style title such as `fix: Correct membership retry handling`. Keep one logical change per commit and say why it is needed.

## Build and test

Requirements: CMake 3.24+, Ninja, a C++17 compiler, libcurl and zlib development files. C++20 is also tested.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSPLIT_WARNINGS_AS_ERRORS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure --no-tests=error
```

Useful variants:

- `-DSPLIT_SANITIZER=address`, `undefined`, or `thread` for sanitizer runs.
- `-DSPLIT_DEVICE_PROFILE=ON -DCMAKE_BUILD_TYPE=MinSizeRel` for the device footprint build.
- `-DSPLIT_CONFORMANCE_DIR=/path/to/rust-client/conformance -DSPLIT_REQUIRE_CONFORMANCE=ON` for the shared
  conformance suite. CI supplies a pinned suite. If you do not have that checkout, the local conformance test is
  skipped; do not describe that as full conformance coverage.
- `-DSPLIT_DART_FIXTURES_DIR=/path/to/shared_data` for the optional Dart shared fixtures.

The test binary also accepts a name filter, for example `build/split_tests version`, `build/split_tests redis`, or
`build/split_tests flavor`.

## Integration checks by change type

Run the rows that apply to your change. Do not treat a successful unit-test process without its required fixtures as
integration coverage.

| Change | Required local evidence |
| --- | --- |
| Core evaluation, hashing, validation | Unit tests plus the full shared conformance suite when available. Do not edit a conformance case to make it pass. |
| HTTP, sync, streaming, readiness, delivery | Runtime tests against `tests/mock_server.cpp`; include failure, retry, timeout, and shutdown paths where relevant. |
| Client-side keys and memberships | Tests covering the first key and additional keys, per-key readiness, membership updates, and rejected keys. |
| Redis or storage wrapper | Loopback Redis fixtures below, including every fixture family affected by the change. |
| Public API or ABI | API/ABI review, `tools/check-abi.sh` on Linux with libabigail, release notes, and the appropriate semver update. |
| CMake install or package layout | `tools/check-package-acceptance.sh archive` and the `split_package` CTest shown in `README.md`. |
| Commons/product compatibility | `tools/check-version-compatibility.sh client_side` and `tools/check-version-compatibility.sh server_side`. |
| vcpkg or Conan metadata | `cmake -DSOURCE_DIR="$PWD" -P cmake/check-packaging-versions.cmake`, plus the relevant acceptance mode (`vcpkg` or `conan`). |
| Version strings or release metadata | `build/split_tests version` and `build/split_tests flavor`; verify `SplitSDKVersion` and impression-listener metadata, not only the manifest. |
| Documentation or examples | Build and run the affected example. Registry guide changes also run `split_vcpkg_registry_check_guide`. |

### Loopback Redis integration tests

These fixtures bind only to loopback and use test-generated certificates, not credentials. They require `redis-server`,
`redis-cli`, and `openssl`.

```sh
tools/redis-fixtures.sh /tmp/split-redis /tmp/split-redis.env
source /tmp/split-redis.env
build/split_tests redis
tools/redis-fixtures.sh --stop /tmp/split-redis
```

Always stop the fixtures, including after a failure. Required-fixture jobs cover single-node, Sentinel, Cluster, and TLS
modes. A missing required fixture must fail the check rather than be counted as a skipped success.

### Package and compatibility checks

```sh
# Manifest versions and commons minima
cmake -DSOURCE_DIR="$PWD" -P cmake/check-packaging-versions.cmake

# Archive contents, install layouts, missing/incompatible dependencies, and consumers
tools/check-package-acceptance.sh archive

# Commons minimum, a compatible commons, and rejection of an incompatible commons
tools/check-version-compatibility.sh client_side
tools/check-version-compatibility.sh server_side
```

For a commons-only release, also run `tools/check-commons-release.sh OUT_DIR split-commons-v<version>`. For API/ABI
changes, run `tools/check-abi.sh` on Linux with `abidiff` installed. Conan and vcpkg have separate acceptance modes;
use them when changing those package paths.

### Live and device checks

Live staging is optional for ordinary PRs and is never a place for credentials in the repository. Use only an approved
test environment and a protected credential file or environment variable supplied outside the checkout. Do not paste SDK
keys into source, issues, logs, commits, or CI output.

For ARMv7/AArch64 work, the `cpp_client_rdk_dev` pipeline cross-builds, runs tests under QEMU, and builds installed
package consumers. Use `package_source=source` for a non-publishing source-only run. Emulation is not evidence from real
RDK/EntOS hardware; call out that limitation in the PR.

## CI checks

Harness `cpp_client_ci` runs on pull requests. The older `.github/workflows/ci.yml` is not the active CI definition.

| Pipeline/stage | What it verifies |
| --- | --- |
| `quality` | `tools/format.sh --check` and `tools/check-code-quality.sh` |
| `linux_debug` | GCC and Clang, C++20 Debug, no sanitizer and ASan+UBSan, unit tests and pinned conformance |
| `redis_consumer` | Required loopback Redis integration fixtures |
| `package_install` | Static/shared installs, `find_package` consumers, and archive acceptance |
| `version_compatibility` | Client/server compatibility with minimum, compatible, and incompatible commons versions |
| `device_profile_size` | Device-profile MinSizeRel build, tests, and library sizes |
| `cpp_client_package` | Standalone archives, clean-prefix consumers, required SBOM evidence, and ABI check; does not publish SDK packages |
| `cpp_client_rdk_dev` | ARMv7/AArch64 cross-build, QEMU tests, and installed consumers; use source-only mode for validation |
| `split_vcpkg_registry_check_guide` | The registry guide's exact examples against its pinned baseline |

OpenFeature provider changes belong in `split-openfeature-provider-cpp-client` and also need that repository's package,
C++17/C++20, consumer, and simple-client checks.

## Before you commit

```sh
tools/format.sh                 # clang-format; use --check to only report
tools/check-code-quality.sh     # layering and function size; needs `pip install lizard`
ctest --test-dir build --output-on-failure --no-tests=error
```

Warnings are errors (`-Wall -Wextra -Wpedantic -Werror`). To try a Linux compiler with an already running Docker daemon,
use `tools/docker-check.sh ubuntu:22.04 20 address` (GCC 11, C++20) or
`tools/docker-check.sh ubuntu:24.04 17 thread clang`.

## Code rules

### Structure

- **Respect the layers.** `core` is pure, `runtime` does I/O, `sdk` glues, and `include/split` is the public API. The
  quality check fails on an upward include.
- **Functions: at most 60 lines of code and cyclomatic complexity 15.** Split by extracting a named function, not by
  adding a comment. `tools/code-quality-baseline.txt` lists pre-existing exceptions; it may only shrink. Lowering it is
  welcome; adding to it needs a reason in review.
- **Files: aim for under 500 lines**, with one cohesive responsibility.
- **One flavour seam.** Shared runtime code never tests `device_key`. Add a member to `Flavor` instead; see
  `ARCHITECTURE.md`.

### Readability

- Name domain concepts (`membership`, `impression`, `treatment`), not storage details.
- Comments explain why or state a contract (threading, ownership, failure behavior); they do not repeat the code.
- Public-header comments describe the caller's contract, not implementation history.
- Prefer a small type or enum over a bool or magic string that carries meaning.

### Safety

- **RAII everywhere.** No `delete`, and `new` only for a private constructor called by a factory function. Use
  `std::lock_guard` or `std::unique_lock`, never bare `lock()`/`unlock()` on a mutex.
- **Threads:** every thread a component starts is joined in its destructor or `Stop()`. `Stop()` is safe to call twice
  and from any thread. A new thread needs a start/stop test.
- **No exception escapes the public API** except constructors (and `BlockUntilReady`). `TryCreate` is the non-throwing
  construction path and shares `src/sdk/try_create.hpp` across factories. Internal code may throw; the boundary catches
  and logs it.
- **Never log or store a secret** (SDK key or credentials). Use `MaskKey` for the SDK key. Keep targeting keys,
  attributes, customer data, headers, certificates, and proxy credentials out of logs and test artifacts.

## Tests

- Every behavior change has a test in the same commit. A bug fix starts with a test that fails before the fix.
- Evaluation, hashing, and validation behavior must keep passing the shared conformance suite. If a case seems wrong,
  raise it instead of editing it to pass.
- Test network behavior against `tests/mock_server.cpp`, not mocks of the SDK's own classes.
- Tests are deterministic: wait on a condition with a timeout, not a fixed sleep for another thread.
- Test startup and shutdown, retries, queue limits, and error paths when changing lifecycle or delivery code.

## Public API changes

The headers in `include/split` are a contract with every customer. A signature, default, error kind, or field-meaning
change needs explicit review and a semver update with release notes. Adding an optional field with a safe default is
fine; changing what an existing field does is not.

## Dependencies

A new third-party dependency, or a pinned-version change in `cmake/dependencies.cmake`, needs approval first. State the
package, why a few lines of local code would not do, its license, and the platforms it builds on. Keep dependency hashes
and third-party notices in sync.

## Pull-request checklist

- [ ] The change is focused and includes tests for new behavior and regressions.
- [ ] `tools/format.sh --check` and `tools/check-code-quality.sh` pass.
- [ ] Relevant unit, integration, packaging, and documentation checks pass.
- [ ] Public API/ABI and compatibility impacts are explained.
- [ ] `versions/`, changelogs, vcpkg/Conan metadata, and documentation are updated only when required.
- [ ] No secrets, customer data, generated build artifacts, or credentials are committed.
- [ ] CI is green and review findings are addressed.
- [ ] No direct push to `main`, release tag, registry baseline, or package publication is made without the required
      release-owner approval.
