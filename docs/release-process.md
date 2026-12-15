# Release process

Draft of 18 November 2026. It turns the "Release gates" in the README into steps, says which gate has evidence from the
Harness pipelines today, and lists what the owner still has to decide. Nothing here has been used for a release yet:
all three library versions are `0.0.0`.

## What is released

Three libraries, each versioned on its own in `versions/` (see `versions/README.md`): `split_commons`,
`split_server_side` and `split_client_side`. `tools/package-release.sh` creates one archive per component, named
after that component's version. Product archives do not include commons; their manifests record the separately
installed commons version they require. The service sees `cpp_st-<version>` (client side) or `cpp_mt-<version>`
(server side).

### Commons-only releases

Commons has a release process independent of both product versions. Edit `versions/commons`,
`changelogs/commons.md`, and `packaging/vcpkg/ports/split-commons/vcpkg.json`; the manifest's `version` must match
`versions/commons`. Then run `tools/check-commons-release.sh OUT_DIR`. The check validates that metadata, configures
a build with both products off, creates the archive and checksum, verifies that no product files are present, and
builds and runs a consumer against only the extracted commons prefix. A tag passed as the optional second argument
must be `split-commons-v<version>`, matching `versions/commons`.

Tag the verified release commit `split-commons-v<version>` and push that tag. The `Commons release checks` workflow
checks the tag, changelog, and vcpkg manifest versions and repeats the standalone archive check without building
either product. It deliberately passes `LIBRARIES=commons` to the shared packaging-version validator; the normal
`split_packaging_versions` test still checks all three ports. The tag workflow does not upload artifacts, create a
GitHub or Harness release, or publish to a package registry.

## Versioning and compatibility

- Semantic versioning per library. The public headers in `include/split` are the contract (`CONTRIBUTING.md`, "Public
  API changes"): a removed or reordered field, a changed default, a changed error kind or the changed meaning of a
  field is a major version. A new optional field with a safe default, a new method or a new event is a minor version.
  A fix with no header change is a patch.
- A product package requires the `split_commons` version it was built against; a commons change that affects a
  product means releasing that product too.
- No stable ABI. A shared build is only compatible with code compiled against the same headers (see `config.hpp`).
  Release notes say so on every release.
- The first release must not be `0.0.0`: pick the number, and confirm with the service owners that the `cpp_st-` and
  `cpp_mt-` language tags are accepted (README release gate 8).

## Gates and where the evidence comes from

| # | README gate | Evidence today | State |
|---|---|---|---|
| 1 | Unit tests and the full conformance suite, ASan + UBSan, TSan, C++17 and C++20 | Harness `cpp_client_ci`: Linux amd64 and arm64, macOS arm64. TSan on amd64 and arm64. Runs #10 and #11 passed | met on the runs checked; no MSVC job, no sanitizer on macOS |
| 2 | Static and shared package install and `find_package` consumers | `package_install` stage, 4 matrix jobs (shared on and off, OpenFeature on and off) | met on Linux; macOS install not checked in the pipeline, Windows not in it |
| 3 | OpenFeature tests and package | `openfeature` and `package_install` stages | met |
| 4 | `versions/` holds the release version | manual | open: all `0.0.0` |
| 5 | Licence included | `LICENSE` in the repository and installed package | met; distribution approval is separate |
| 6 | Third-party notices complete | `THIRD-PARTY.txt` is generated at install; system dependencies are listed only | open: nobody reviewed completeness |
| 7 | Redis tests with every fixture | `redis_consumer` stage (`tools/redis-fixtures.sh`); run #12 passed | met |
| 8 | Backend accepts the SDK version and telemetry; customer integration validated | none | open |

README gate 1 also names MSVC, and gate 2 names macOS and Windows installs. The Harness pipeline has no Windows
stage, so those parts cannot be met until one is added or the gate is reworded.

## Cutting a release

1. Create a release branch from the commit that passed the `nightly` profile of `cpp_client_ci` (arm64 and macOS
   inputs on). That run, not a local one, is the evidence.
2. Edit `versions/<library>` and `changelogs/<library>.md` for each library that changes. Keep the matching
   `packaging/vcpkg/ports/<package>/vcpkg.json` `version` in sync; `split_packaging_versions` checks all three ports.
3. Run the soak pipeline `cpp_client_soak` with the longest duration the stage timeout allows and read
   `summary.md`; a failed check blocks the release.
4. For each component being released, including `commons` when it changed, build and run
   `tools/package-release.sh COMPONENT BUILD_DIR OUT_DIR`; keep the `.tar.gz` and its `.sha256`. Product archives
   require the matching separately packaged commons.
5. Install the commons archive, then install each required product archive on top, and build `examples/device`
   (client side) or `examples/offline` (server side) against the resulting prefix.
6. For commons, use the `split-commons-v<version>` tag and non-publishing validation workflow above. For products,
   tag `<library>-v<version>` on the release commit, attach the archives, and write release notes that list header
   changes, behaviour changes and known gaps from `docs/risk-strategy.md`.

## Rollback and support: decisions the owner has to make

These are not written because they are not ours to invent.

- **Rollback.** A device that received a bad build needs the customer's own update channel; the SDK has no remote
  kill switch for itself. What the SDK can offer: `Config::sync_enabled = false` stops polling, and the persistent
  cache keeps the last good definitions. Decide how long old versions stay supported and how a customer is told.
- **Support owner.** Who answers a device problem report, in which channel, and with what first response time.
- **Vulnerability reports.** There is no `SECURITY.md`. Before the repository is opened, say where reports go and how
  fast they are answered.
- **Dependency advisories.** Dependencies are pinned and hashed (`cmake/dependencies.cmake`) and nobody checks them
  for new advisories. Decide who reviews them, how often, and who releases a patch when one lands.
