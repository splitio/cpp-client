# Package-manager recipes

The library is three packages with their own versions (`../versions/`), like the Dart SDK's three pub packages:
`split-commons`, `split-server-side` and `split-client-side`. A product requires the commons; install the one you use.

## Conan 2

```sh
conan create packaging/conan/commons --build=missing
conan create packaging/conan/server_side --build=missing     # or client_side
```

Each recipe reads its version from `versions/`, and has a `test_package/` that links the package and runs. A product
recipe requires exactly the commons version in `versions/commons`. Consume with `find_package(split-server-side)` and
`split::server_side` (or `split-client-side`, `split::client_side`).

## vcpkg

The ports are overlay ports that build the checkout they sit in (a registry port would fetch the release tag instead):

```sh
vcpkg install split-server-side --overlay-ports=packaging/vcpkg/ports   # or split-client-side
```

`cmake/check-packaging-versions.cmake` (the `split_packaging_versions` test) fails when a port's `version` differs from
`versions/`; edit both on a release.

## Not covered yet

The OpenFeature provider is not packaged: the OpenFeature C++ SDK it needs has no Conan or vcpkg package. Build it from
source (`-DSPLIT_OPENFEATURE=ON`) or use the release archive made by `tools/package-release.sh --with-openfeature`.
