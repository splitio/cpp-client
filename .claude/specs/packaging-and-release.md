# Packaging and release contracts

Read `docs/release-process.md` and `versions/README.md` for the full process.

## Version sources and identity

- `versions/commons`, `versions/client_side`, and `versions/server_side` are the version sources of truth.
- The full version, including an optional prerelease suffix, feeds `CommonsVersion()`, `ClientSideVersion()`,
  `ServerSideVersion()`, `cpp_st-<version>`, and `cpp_mt-<version>`.
- CMake project/package versions must remain numeric because CMake rejects prerelease suffixes. The SDK separates the
  numeric package version from the full compiled identity string.
- vcpkg uses `version` for numeric releases and `version-semver` for prereleases. Prereleases sort below the numeric
  release, for example `0.3.0-beta < 0.3.0`.
- Beta product manifests must require the beta commons minimum, not `>=` the higher numeric release. Conan ranges use the
  numeric core for the upper boundary and enable prerelease resolution where needed.

## Required consistency checks

When versions or package metadata change, verify all applicable items:

1. `cmake -DSOURCE_DIR="$PWD" -P cmake/check-packaging-versions.cmake`.
2. `build/split_tests version` and `build/split_tests flavor`.
3. `tools/check-version-compatibility.sh client_side` and `server_side`.
4. `tools/check-package-acceptance.sh archive` and the relevant Conan/vcpkg acceptance mode.
5. `tools/check-abi.sh` for API/ABI changes and `tools/check-commons-release.sh` for commons-only releases.
6. The `cpp_client_package` pipeline for standalone archives, clean consumers, SBOM, and ABI evidence.

## Tags and registry

Release tags are `split-commons-v<version>`, `split-client-side-v<version>`, and `split-server-side-v<version>`; the
provider uses `v<version>`. Do not create, move, or delete tags without explicit release-owner approval. Never silently
move a published tag: if a correction is explicitly approved, update the annotated tag and every registry/Microsoft port
REF and SHA512 together.

The registry release generator accepts numeric and prerelease SDK tags. It emits `version-semver` for prereleases and
`version` for numeric releases, and rewrites same-release commons minima to the prerelease where required.

After a registry change, validate all four consumer scenarios: client-side, server-side, both products, and OpenFeature.
Confirm the linked version strings, not only package resolution. Merge and sync the registry, then explicitly update the
cpp-client README, registry install guide, provider simple-client configuration, and Confluence baseline.

No SDK packages are published by `cpp_client_package` or by a source-only RDK run. Publication, tag mutation, registry
baseline changes, and release documentation updates require the appropriate owner approval.
