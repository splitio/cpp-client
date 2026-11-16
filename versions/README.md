# Versions

Each library has its own version, in a one-line file here, the way each Dart package has its own `pubspec.yaml`
`version:`:

| File | Library | Reports as |
|---|---|---|
| `commons` | `split_commons` | (not sent to the service) |
| `server_side` | `split_server_side` | `cpp_mt-<version>` |
| `client_side` | `split_client_side` | `cpp_st-<version>` |

On a release, edit only the file of the library that changes, and its changelog (`changelogs/<library>.md`). `CMakeLists.txt` reads these files;
the compiled-in constants, the shared-library version and the installed package versions all come from them. A product
package requires the `split_commons` version it was built against, so no constraint is written by hand.
