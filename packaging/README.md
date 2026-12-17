# Package-manager recipes

The library is three packages with their own versions (`../versions/`), like the Dart SDK's three pub packages:
`split-commons`, `split-server-side` and `split-client-side`. A product requires the commons; install the one you use.

## Conan 2

```sh
conan create packaging/conan/commons --build=missing
conan create packaging/conan/server_side --build=missing     # or client_side
```

Each recipe reads its version from `versions/`, and has a `test_package/` that links the package and runs. A product
recipe records the commons version in `versions/commons` as its minimum and accepts the compatible range documented
in `versions/README.md`: patches in the same `0.x` minor series, or releases in the same major series from `1.0.0`.
Consume with `find_package(split-server-side)` and `split::server_side` (or `split-client-side`, `split::client_side`).

## vcpkg

The ports are overlay ports that build the checkout they sit in (a registry port would fetch the release tag instead):

```sh
vcpkg install split-server-side --overlay-ports=packaging/vcpkg/ports   # or split-client-side
```

`cmake/check-packaging-versions.cmake` (the `split_packaging_versions` test) fails when a port's `version` differs from
`versions/`; edit both on a release.

## The OpenFeature provider

The provider lives in the separate `split-openfeature-provider-cpp` repository. It is no longer part of the
`split-commons` CMake package or these Conan and vcpkg recipes; install the commons and product you use here, then build
the provider from that repository.
