# Release process

This document turns the "Release gates" in the README into steps, records the available Harness pipeline evidence,
and lists the decisions the owner still has to make. The engineer running the release is the **release owner** and owns
the publication and documentation-synchronization steps below through completion. Historical evidence and examples
retain their original dates and versions; the current release versions are always the values in `versions/`.

## What is released

Three libraries, each versioned on its own in `versions/` (see `versions/README.md`): `split_commons`,
`split_server_side` and `split_client_side`. `tools/package-release.sh` creates one archive per component, named
after that component's version. Product archives do not include commons; their manifests record the separately
installed commons version they require. The service sees `cpp_st-<version>` (client side) or `cpp_mt-<version>`
(server side).

### Commons-only releases

Commons has a release process independent of both product versions. Edit `versions/commons`,
`changelogs/commons.md`, and `packaging/vcpkg/ports/split-commons/vcpkg.json`; the manifest's `version` or
`version-semver` must match `versions/commons`. Then run `tools/check-commons-release.sh OUT_DIR`. The check validates that metadata, configures
a build with both products off, creates the archive and checksum, verifies that no product files are present, and
builds and runs a consumer against only the extracted commons prefix. A tag passed as the optional second argument
must be `split-commons-v<version>`, matching `versions/commons`.

Tag the verified release commit `split-commons-v<version>` and push that tag. The `Commons release checks` workflow
checks the tag, changelog, and vcpkg manifest versions and repeats the standalone archive check without building
either product. It deliberately passes `LIBRARIES=commons` to the shared packaging-version validator; the normal
`split_packaging_versions` test still checks all three ports. The tag workflow does not upload artifacts, create a
GitHub or Harness release, or publish to a package registry.

## Versioning and compatibility

- Each library uses the independent semantic-versioning and API/ABI bump policy in `versions/README.md`. Before
  `1.0.0`, breaking API or ABI changes require a minor bump; patch releases preserve API and ABI compatibility. From
  `1.0.0` onward, breaking changes require a major bump.
- A product package records the `split_commons` version it was built against as its minimum. It accepts patches in
  the same `0.x` minor series, or releases in the same major series from `1.0.0` onward, as defined in
  `versions/README.md`; a commons change that affects a product means releasing that product too.
- Prerelease tags use the same form with a suffix, such as `0.3.0-beta`. vcpkg manifests use `version-semver` for
  prereleases and `version` for numeric releases. A prerelease sorts below its numeric release, so beta products must
  require the beta commons minimum rather than the higher numeric minimum.
- Shared libraries use the numeric core as CMake `VERSION`; the full version, including a prerelease suffix, is the
  compiled SDK identity sent in `cpp_st` and `cpp_mt`. The soname is `major.minor` while the major is `0`, and `major`
  from `1.0.0` onward; therefore `0.1.0` has soname `0.1`. Consumers must rebuild when the soname changes. Release
  notes must call out API and ABI changes.
- Confirm with the service owners that the `cpp_st-0.1.0` and `cpp_mt-0.1.0` language tags are accepted (README
  release gate 7).

## Gates and where the evidence comes from

| # | README gate | Evidence today | State |
|---|---|---|---|
| 1 | Unit tests and the full conformance suite, ASan + UBSan, TSan, C++17 and C++20 | Harness `cpp_client_ci`: Linux amd64 and arm64, macOS arm64. TSan on amd64 and arm64. Runs #10 and #11 passed | met on the runs checked; no MSVC job, no sanitizer on macOS |
| 2 | Static and shared package install and `find_package` consumers | `package_install` stage, static and shared matrix jobs | met on Linux; macOS install not checked in the pipeline, Windows not in it |
| 3 | `versions/` holds the release version | `split_packaging_versions` and `version_test` | met for the initial development version: all `0.1.0` |
| 4 | Licence included | `LICENSE` in the repository and installed package | met; distribution approval is separate |
| 5 | Third-party notices complete | `THIRD-PARTY.txt` is generated at install; system dependencies are listed only | open: nobody reviewed completeness |
| 6 | Redis tests with every fixture | `redis_consumer` stage (`tools/redis-fixtures.sh`); run #12 passed | met |
| 7 | Backend accepts the SDK version and telemetry; customer integration validated | none | open |

README gate 1 also names MSVC, and gate 2 names macOS and Windows installs. The Harness pipeline has no Windows
stage, so those parts cannot be met until one is added or the gate is reworded.

## Cutting a release

1. Create a release branch from the commit that passed the `nightly` profile of `cpp_client_ci` (arm64 and macOS
   inputs on). That run, not a local one, is the evidence.
2. Edit `versions/<library>` and `changelogs/<library>.md` for each library that changes. Keep the matching
   `packaging/vcpkg/ports/<package>/vcpkg.json` `version` or `version-semver` in sync. When commons changes, also update the `version>=`
   minimum in both product vcpkg manifests to the new built-against version; `split_packaging_versions` checks all
   of these values. Compiled-in and installed package versions and Conan compatibility ranges come from `versions/`.
3. On Linux, run `tools/check-abi.sh` (needs libabigail's `abidiff`). It builds each library shared at its last
   release tag and at the release commit and fails when the ABI changed while the soname did not, which a patch
   release must never do. The `cpp_client_package` pipeline runs it as its `ABI check` step; keep that step's report
   with the release evidence.
4. Run the soak pipeline `cpp_client_soak` with the longest duration the stage timeout allows and read
   `summary.md`; a failed check blocks the release.
5. For each component being released, including `commons` when it changed, build and run
   `tools/package-release.sh COMPONENT BUILD_DIR OUT_DIR`; keep the `.tar.gz` and its `.sha256`. Product archives
   require the matching separately packaged commons.
6. Install the commons archive, then install each required product archive on top, and build `examples/device`
   (client side) or `examples/offline` (server side) against the resulting prefix.
7. For commons, use the `split-commons-v<version>` tag and non-publishing validation workflow above. For products,
   tag `split-client-side-v<version>` or `split-server-side-v<version>` on the release commit. Prerelease tags may carry
   a suffix such as `-beta`. Do not silently move or delete a published tag; if a correction is explicitly approved,
   update the annotated tag and every registry/Microsoft port REF and SHA512 together. After receiving publishing
   approval, attach the archives and write release notes that list header changes, behaviour changes and known gaps
   from `docs/risk-strategy.md`. Product release notes must also identify the commons version built against and link to
   the compatibility rule in `versions/README.md`.
8. **Publish and review the registry update.** The release owner runs `split_vcpkg_registry_release_cpp_client`
   with `tag` set to the approved `split-commons-v<x.y.z>`, `split-client-side-v<x.y.z>`, or
   `split-server-side-v<x.y.z>` release, including commons-only releases and prerelease suffixes. The generator emits
   `version-semver` for prereleases and `version` for numeric releases. Set `registry_branch=main`,
   `port_version=0` for a new release, and **`dry_run=false` explicitly**. The default `dry_run=true` only generates
   and tests the ports; it pushes no branch and opens no PR. When several SDK release tags point at the same commit,
   one run releases all of those SDK ports together. The publishing run generates the SDK ports, runs the registry
   install tests, pushes a release branch, and opens a registry PR; it does not merge that PR automatically. The
   release owner reviews the diff and test evidence, merges the PR, and records the resulting registry `main` commit
   as the released registry baseline.
9. **Advance the documentation pins explicitly.** The release owner, not the registry automation, updates both:
   - `split-vcpkg-registry/docs/install-guide.md`: the registry baseline and package versions in the customer guide.
   - `cpp-client/README.md`: the release tags, version references, and registry baseline in the installation examples.
   For independently versioned releases, change the examples for the product being released and any required commons
   minimum; do not mechanically change unrelated product tags. A newer registry baseline can make additional package
   versions available, so verify that the complete example remains compatible. The registry guide owns the OpenFeature
   provider configuration, while this repository owns its direct SDK examples; the release owner keeps them consistent.
10. **Validate the published instructions.** Run `split_vcpkg_registry_check_guide` for the registry guide, and build
    the README's `FetchContent` and tagged-source install consumers for the affected product. Include the registry PR,
    documentation PR, and validation runs with the release evidence. Finish these documentation updates before
    announcing the release; the registry pipeline does not update these files or their pins automatically.

## Rollback and support: decisions the owner has to make

These are not written because they are not ours to invent.

- **Rollback.** A device that received a bad build needs the customer's own update channel; the SDK has no remote
  kill switch for itself. What the SDK can offer: `Config::set_sync_enabled(false)` stops polling, and the persistent
  cache keeps the last good definitions. Decide how long old versions stay supported and how a customer is told.
- **Support owner.** Who answers a device problem report, in which channel, and with what first response time.
- **Vulnerability reports.** There is no `SECURITY.md`. Before the repository is opened, say where reports go and how
  fast they are answered.
- **Dependency advisories.** Dependencies are pinned and hashed (`cmake/dependencies.cmake`) and nobody checks them
  for new advisories. Decide who reviews them, how often, and who releases a patch when one lands.
