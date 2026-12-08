# Versions

Each library has its own version, in a one-line file here, the way each Dart package has its own `pubspec.yaml`
`version:`:

| File | Library | Reports as |
|---|---|---|
| `commons` | `split_commons` | (not sent to the service) |
| `server_side` | `split_server_side` | `cpp_mt-<version>` |
| `client_side` | `split_client_side` | `cpp_st-<version>` |

On a release, edit the version file and changelog (`changelogs/<library>.md`) of each library that changes, and update
its vcpkg manifest to the same version. `CMakeLists.txt` reads the version files; the compiled-in constants, shared-library
versions and installed package versions all come from them. `split_packaging_versions` checks that the vcpkg manifests
stay synchronized. A product package records the `split_commons` version it was built against as its minimum.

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

## Shared-library soname

CMake sets the shared library's `VERSION` to the full `<major>.<minor>.<patch>` version. Its `SOVERSION`, and therefore
its soname, is `<major>.<minor>` while the major version is `0`, and just `<major>` from `1.0.0` onward. Static
libraries have no soname.

For the initial `0.1.0` release, each library has soname `0.1`. A `0.1.1` patch release keeps soname `0.1`; a `0.2.0`
release changes it to `0.2`; and `1.0.0` changes it to `1`. Each library carries its own version and soname.
