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

Optional and off by default. It is part of `split-commons` (the `split::openfeature` target) and works with either
product's factory. The OpenFeature C++ SDK it needs has no CMake build and no Conan or vcpkg package, so the recipes
download its pinned release (checked by hash, the same one `cmake/openfeature-source.cmake` uses) and compile it into the
provider; only Abseil comes from the package manager.

```sh
conan create packaging/conan/commons --build=missing -o 'split-commons/*:openfeature=True'
conan create packaging/conan/server_side --build=missing -o 'split-commons/*:openfeature=True'   # consumers: split::openfeature
vcpkg install "split-commons[openfeature]" split-server-side --overlay-ports=packaging/vcpkg/ports
```

Without the option the provider and Abseil are not built. The Conan `test_package` of each recipe also builds a consumer
of `split::openfeature` when the option is on.
