# Harness contributor CI

Harness pipelines are the required contributor checks for cpp-client. GitHub Actions `CI` is manual-only and retained for diagnostics; it is not the required PR gate. `commons-release.yml` is unchanged.

## Pull-request checks

| Pipeline and trigger | Required coverage |
| --- | --- |
| `cpp_client_ci` / `cpp_client_pr` | Formatting and structural quality; GCC and Clang builds with and without ASan/UBSan; unit tests and the pinned conformance suite; loopback Redis single-node, Sentinel, Cluster, and TLS fixtures; static/shared package installation and isolation; client/server version compatibility; device-profile size; native macOS Debug and Release builds. |
| `cpp_client_tsan_pr` / `cpp_client_tsan_pr_trigger` | A dedicated ThreadSanitizer build and the pinned conformance suite on Linux amd64. This is a separate pipeline so it cannot cancel the main PR CI run through auto-abort rules. |
| `cpp_client_windows_pr` / `cpp_client_windows_pr_trigger` | Native Windows amd64 with Visual Studio 2022, C++20, and warnings as errors: build, unit tests, and package-consumer validation. The external conformance suite is not duplicated on Windows; its full shared cases run in the Linux/macOS Harness pipelines. |
| `cpp_client_package` / `cpp_client_package_pr` | Standalone commons, client-side, and server-side archives; checksum and component checks; clean-prefix consumers; exact-commit SPDX SBOM generation; and the ABI check. SDK packages are not published. |
| `common_checks` | Secret scanning and commit-message validation. |
| `aicr` | AI code review and team rules. |

The external conformance suite is pinned by commit in the Harness pipelines. It does not depend on GitHub repository variables or credentials. Windows uses the native unit and package tests rather than requiring another checkout of that private suite.

## Main and scheduled checks

`cpp_client_ci` also supports the `main` and `nightly` profiles for libc++, extended compiler matrices, and optional Arm64 work. The dedicated TSan PR pipeline is additive; the existing `main`/nightly TSan stages remain in place.

The `cpp_client_package` pipeline is also run manually on `main` after significant packaging changes. It does not publish SDK packages, tags, or releases.

## Diagnostic-only GitHub workflow

`.github/workflows/ci.yml` runs only through `workflow_dispatch`. It can be used for additional Linux, macOS, and Windows diagnostics, including its optional external conformance configuration, but it is not the required contributor gate.
