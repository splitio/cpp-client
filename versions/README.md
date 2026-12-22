# Versions

Each library has its own version, in a one-line file here, the way each Dart package has its own `pubspec.yaml`
`version:`:

| File | Library | Reports as |
|---|---|---|
| `commons` | `split_commons` | (not sent to the service) |
| `server_side` | `split_server_side` | `cpp_mt-<version>` |
| `client_side` | `split_client_side` | `cpp_st-<version>` |

On a release, edit the version file and changelog (`changelogs/<library>.md`) of each library that changes, and update
its vcpkg manifest to the same version. When commons changes, also update the `version>=` minimum in both product
vcpkg manifests to the new built-against version. `CMakeLists.txt` and the Conan recipes read the version files; the
compiled-in constants, shared-library versions, installed package versions and Conan ranges come from them. The vcpkg
versions and minimums are maintained explicitly, and `split_packaging_versions` checks that all of them stay synchronized.
A product package records the `split_commons` version it was built against as its minimum.

A version may include a prerelease suffix such as `0.3.0-beta`. The full version, including the suffix, is used by the
compiled SDK identity (`cpp_st` and `cpp_mt`), the version files and changelogs, and vcpkg's `version-semver` field.
Numeric releases use vcpkg's `version` field instead. Prereleases sort below the corresponding numeric release
(`0.3.0-beta < 0.3.0`), so a product built against a prerelease must declare that prerelease as its commons minimum,
not the higher numeric minimum.

CMake project and package-config versions accept only the numeric core (`major.minor.patch`), so the build separates
that core from the full compiled SDK identity. The installed product config therefore uses the numeric core in
`find_dependency(split-commons <core> CONFIG)`, while the product and commons manifests retain the full prerelease
version where their package manager supports it.

All three libraries start at `0.1.0`. Their versions are independent: releasing one library does not require changing
the version of another.

## Bump policy

Apply these rules separately to each library's installed public headers, documented behavior and exported binary
interface. The API includes public signatures and behavior; the ABI also includes exported symbols, object layout and
vtables.

| Change to a library | Version bump |
|---|---|
| A backward-compatible bug fix with no public API or ABI break | Patch |
| A backward-compatible feature or public API addition with no ABI break | Minor |
| A public API or ABI break before `1.0.0` | Minor |
| A public API or ABI break from `1.0.0` onward | Major |

Breaking changes include removing or reordering public fields, changing object size or layout, changing a public
function signature or exported symbol, and changing a documented default, error kind or the meaning of a field. A new
optional field or method is a minor change only when it does not break the existing ABI. In particular, adding a
field to a public struct such as `Config` changes its size and layout, so it is an ABI break even when it has a safe
default.

Before `1.0.0`, a minor release may contain breaking API or ABI changes, so consumers must review the changelog and
rebuild when the minor version changes. Patch releases must preserve API and ABI compatibility. From `1.0.0` onward,
minor and patch releases preserve backward API and ABI compatibility within the major version; `1.0.0` marks the start
of that stable contract.

## Commons-product compatibility

Each product release records the commons version it was built against as its minimum compatible version. Before
commons `1.0.0`, a product accepts patches in that same minor series. From commons `1.0.0` onward, a product accepts
compatible releases in that same major series. It never accepts an older version than the minimum.

| Product built against commons | Accepted commons versions | Examples rejected |
|---|---|---|
| `0.1.0` | `>=0.1.0 <0.2.0` | `0.0.x`, `0.2.0`, `1.0.0` |
| `0.2.0` | `>=0.2.0 <0.3.0` | `0.1.x`, `0.3.0`, `1.0.0` |
| `1.0.0` | `>=1.0.0 <2.0.0` | `0.x`, `2.0.0` |
| `1.2.0` | `>=1.2.0 <2.0.0` | `1.1.x`, `2.0.0` |

The installed product config expresses the minimum with
`find_dependency(split-commons <built-version> CONFIG)`. The installed commons version file uses CMake's
`SameMinorVersion` compatibility while the major is `0`, and `SameMajorVersion` from `1.0.0` onward, which enforces
the upper boundary. Conan product requirements use the equivalent version range. Vcpkg product manifests record the
same minimum with `version>=`; the installed CMake config enforces the upper compatibility boundary for consumers.

This rule is published here and each product's release notes must identify the commons version it was built against.

## Shared-library soname

CMake sets the shared library's `VERSION` to the numeric `<major>.<minor>.<patch>` core. Its `SOVERSION`, and therefore
its soname, is `<major>.<minor>` while the major version is `0`, and just `<major>` from `1.0.0` onward. A prerelease
suffix remains in the compiled SDK identity and package-manager metadata, not in CMake's `VERSION`. Static libraries
have no soname.

For the initial `0.1.0` release, each library has soname `0.1`. A `0.1.1` patch release keeps soname `0.1`; a `0.2.0`
release changes it to `0.2`; and `1.0.0` changes it to `1`. Each library carries its own version and soname.
