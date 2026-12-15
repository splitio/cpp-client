# Build and verify separate component packages

This guide builds `split-commons`, `split-client-side`, and `split-server-side` separately and verifies both sides of the dependency contract:

1. The product imports/requires `split-commons`.
2. The product's own archive or package folder does not contain a private copy of `split-commons`.

## Distribution models

| Method | Product artifact | Where commons comes from |
| --- | --- | --- |
| `tools/package-release.sh` | One `.tar.gz` and `.sha256` per component | A separate commons archive, installed or extracted separately |
| Conan | A package in the Conan cache | The separate `split-commons` package satisfying the product's compatible range |
| vcpkg | Files installed in the selected triplet's installation tree | The separate `split-commons` port in the same installation tree |

**Important:** `tools/package-release.sh` accepts `commons`, `client_side`, or `server_side` and includes only that component in each archive. `--with-openfeature` is valid only with `commons` because the provider is a component of the commons package.

## Prerequisites

From the `cpp-client` repository root:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

Conan and vcpkg use their own build directories and do not require this build directory. The current checkout's component versions are under `versions/`; replace `0.0.0` and `darwin-arm64` below when releasing other versions or platforms.

## 1. Component archives: `package-release.sh`

### Build each component separately

```sh
out="$PWD/dist"

tools/package-release.sh commons build "$out"
tools/package-release.sh client_side build "$out"
tools/package-release.sh server_side build "$out"
```

The default output directory is `dist`; the third argument shown here explicitly selects it. Each invocation creates a `.tar.gz` and `.sha256`. The script refuses to overwrite an existing archive, so use another output directory for a new run.

### Verify that product archives exclude commons

For `client_side`:

```sh
archive="$out/split-client-side-0.0.0-darwin-arm64.tar.gz"

if tar -tzf "$archive" | grep -E 'libsplit_commons|lib/cmake/split-commons'; then
  echo "ERROR: client-side archive contains commons" >&2
  exit 1
fi
```

For `server_side`:

```sh
archive="$out/split-server-side-0.0.0-darwin-arm64.tar.gz"

if tar -tzf "$archive" | grep -E 'libsplit_commons|lib/cmake/split-commons'; then
  echo "ERROR: server-side archive contains commons" >&2
  exit 1
fi
```

No output from either `grep` is the expected result.

### Verify that the product imports commons

Inspect the generated product config without extracting the archive:

```sh
tar -xOf "$out/split-client-side-0.0.0-darwin-arm64.tar.gz" \
  split-client-side-0.0.0-darwin-arm64/lib/cmake/split-client-side/split-client-side-config.cmake \
  | grep 'find_dependency(split-commons'

tar -xOf "$out/split-server-side-0.0.0-darwin-arm64.tar.gz" \
  split-server-side-0.0.0-darwin-arm64/lib/cmake/split-server-side/split-server-side-config.cmake \
  | grep 'find_dependency(split-commons'
```

Expected for the current checkout:

```text
find_dependency(split-commons 0.0.0 CONFIG)
```

The product target also links `split::commons`; commons is not merged into `libsplit_client_side.a` or `libsplit_server_side.a`.

### Verify that the separate commons archive contains commons

```sh
tar -tzf "$out/split-commons-0.0.0-darwin-arm64.tar.gz" \
  | grep 'libsplit_commons\.a$'

tar -tzf "$out/split-commons-0.0.0-darwin-arm64.tar.gz" \
  | grep 'lib/cmake/split-commons/split-commons-config.cmake$'
```

### Extract and build a consumer

```sh
mkdir -p "$out/prefixes"
for archive in "$out"/*.tar.gz; do
  tar -C "$out/prefixes" -xzf "$archive"
done

cmake -S examples/client-side-package-consumer -B build-local-components \
  -DCMAKE_BUILD_TYPE=Release \
  "-DCMAKE_PREFIX_PATH=$out/prefixes/split-commons-0.0.0-darwin-arm64;$out/prefixes/split-client-side-0.0.0-darwin-arm64"
cmake --build build-local-components --parallel
ctest --test-dir build-local-components --output-on-failure
```

For a server-side consumer, use `examples/offline` and the server-side prefix instead:

```sh
cmake -S examples/offline -B build-server-component \
  -DCMAKE_BUILD_TYPE=Release \
  "-DCMAKE_PREFIX_PATH=$out/prefixes/split-commons-0.0.0-darwin-arm64;$out/prefixes/split-server-side-0.0.0-darwin-arm64"
cmake --build build-server-component --parallel
ctest --test-dir build-server-component --output-on-failure
```

These builds prove that `find_package` resolves the separately installed dependency, not merely that the archive excludes it.

## 2. Conan

### Create the packages

```sh
conan create packaging/conan/commons --build=missing
conan create packaging/conan/client_side --build=missing
conan create packaging/conan/server_side --build=missing
```

The client and server recipes install only their own component and do not package commons. They record the commons
version built against as their minimum, accept patches in that same minor series before commons `1.0.0`, and accept
releases in the same major series from `1.0.0` onward. See `versions/README.md` for the complete compatibility rule.

### Verify that the product imports commons

Inspect the dependency graph:

```sh
conan graph info --requires=split-client-side/0.0.0
conan graph info --requires=split-server-side/0.0.0
```

The graph must include a `split-commons` version that satisfies the product's range for the current checkout. An older
minimum or an out-of-range commons version produces a dependency conflict rather than a bundled second copy.

### Verify that the product package folder excludes commons

List the full binary package references:

```sh
conan list 'split-client-side/0.0.0#*:*' --format=compact
conan list 'split-server-side/0.0.0#*:*' --format=compact
```

Use the full reference from the listing, including recipe revision, package ID, and package revision when necessary:

```sh
client_pkg="$(conan cache path 'split-client-side/0.0.0#<rrev>:<package-id>#<prev>')"
server_pkg="$(conan cache path 'split-server-side/0.0.0#<rrev>:<package-id>#<prev>')"
```

For a single known package ID, the shorter form also works:

```sh
client_pkg="$(conan cache path 'split-client-side/0.0.0:<package-id>')"
server_pkg="$(conan cache path 'split-server-side/0.0.0:<package-id>')"
```

Inspect the package folders read-only:

```sh
find "$client_pkg" -name 'libsplit_commons*' -print
find "$server_pkg" -name 'libsplit_commons*' -print
cat "$client_pkg/conaninfo.txt"
cat "$server_pkg/conaninfo.txt"
```

The `find` commands should print nothing. `conaninfo.txt` records the product's requirements, including `split-commons`. The product package should contain its own library, headers, license, and Conan metadata, not a private commons library.

Conan does not normally produce a raw `.tar.gz` for each local recipe; it stores package folders in its cache. `conan cache path` is the appropriate archive-content equivalent for this verification.

## 3. vcpkg

### Install the packages into a local destination

```sh
vcpkg install split-client-side \
  --overlay-ports=packaging/vcpkg/ports \
  --x-install-root="$PWD/dist/vcpkg-installed"

vcpkg install split-server-side \
  --overlay-ports=packaging/vcpkg/ports \
  --x-install-root="$PWD/dist/vcpkg-installed"
```

To include OpenFeature, install it through the commons feature:

```sh
vcpkg install 'split-commons[openfeature]' split-client-side \
  --overlay-ports=packaging/vcpkg/ports \
  --x-install-root="$PWD/dist/vcpkg-installed"
```

### Verify that the product imports commons

Inspect the installation plan without building:

```sh
vcpkg install split-client-side \
  --overlay-ports=packaging/vcpkg/ports \
  --x-install-root="$PWD/dist/vcpkg-installed" \
  --dry-run
```

After installation, list the independently installed ports:

```sh
vcpkg list --x-install-root="$PWD/dist/vcpkg-installed" | grep -E '^split-(commons|client-side|server-side)'
```

Also inspect the product CMake config under the selected triplet:

```sh
find dist/vcpkg-installed \
  -path '*/share/split-client-side/split-client-side-config.cmake' \
  -exec grep -H 'find_dependency(split-commons' {} \;

find dist/vcpkg-installed \
  -path '*/share/split-server-side/split-server-side-config.cmake' \
  -exec grep -H 'find_dependency(split-commons' {} \;
```

### Verify the product's component contents

The product portfiles call only:

```text
split_install_component(client_side)
```

or:

```text
split_install_component(server_side)
```

Their comments explicitly state that commons comes from the separate `split-commons` port. To see the independently installed files:

```sh
find dist/vcpkg-installed -name 'libsplit_client_side*' -print
find dist/vcpkg-installed -name 'libsplit_server_side*' -print
find dist/vcpkg-installed -name 'libsplit_commons*' -print
```

The first two locate the product libraries; the third locates the separate commons dependency in the same installation tree.

**Do not use `find dist/vcpkg-installed -name 'libsplit_commons*'` as an absence assertion.** vcpkg installs dependencies into one shared triplet directory, so commons should be present there as a separately listed port. vcpkg does not normally create a per-product `.tar.gz`; verify the port's component installation and `vcpkg list` output instead of treating the whole triplet directory as a product archive.

## What each check proves

- **Archive exclusion:** the product artifact/package folder has no private `libsplit_commons`.
- **Dependency declaration:** `find_dependency(split-commons ...)`, Conan requirements, or vcpkg port dependencies import the shared component.
- **Consumer build:** the package manager or CMake resolves that external dependency and the consumer compiles/links/runs successfully.
- **Version mismatch:** a consumer should reject an installed commons version that does not satisfy the product's generated requirement. Changing an archive filename alone does not change the built package metadata; build that commons version separately for a real mismatch test.

## Local verification status

The component-archive method was executed locally: all three archives were generated and extracted, product archives were checked for commons exclusion, and a consumer using separate client, server, and commons prefixes built and ran successfully. Conan 2.35.0 was also executed: all three recipes and their `test_package` consumers passed, neither product package contained `libsplit_commons`, a combined client/server consumer built and ran with one resolved commons, and both products rejected a graph containing incompatible `split-commons/9.9.9`. vcpkg 2026-11-30 was also executed: all three ports installed successfully, the product package directories contained no private `libsplit_commons`, a combined client/server consumer built and ran with one shared installation, both products failed clearly with commons missing, and both rejected incompatible `split-commons/9.9.9`. The build required `pkg-config`, which was supplied on `PATH` using vcpkg's already-built `pkgconf` binary.
