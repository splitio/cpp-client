#!/usr/bin/env bash
# Makes the release archive of one product from a built tree: the commons plus that product, nothing of the
# other product. The archive is named after the product's own version and records the commons version it
# carries, because the two are released independently (versions/).
#
#   tools/package-release.sh PRODUCT BUILD_DIR [OUT_DIR] [--with-openfeature]
#
# PRODUCT is server_side or client_side. BUILD_DIR is a configured and built tree (cmake --build). OUT_DIR
# defaults to dist/. The archive is OUT_DIR/split-<product>-<version>-<system>-<machine>.tar.gz with a
# .sha256 next to it; it unpacks into a directory of the same name that is a CMake prefix:
#
#   cmake -S consumer -B build -DCMAKE_PREFIX_PATH=/path/to/split-server-side-<version>-...
#   (find_package(split-server-side CONFIG REQUIRED), link split::server_side)
set -euo pipefail

usage() {
    sed -n '2,13p' "$0" | sed 's/^# \{0,1\}//'
    exit 2
}

product="${1:-}"
build_dir="${2:-}"
[[ -n "$product" && -n "$build_dir" ]] || usage
shift 2
out_dir="dist"
with_openfeature=0
for arg in "$@"; do
    case "$arg" in
        --with-openfeature) with_openfeature=1 ;;
        -*) usage ;;
        *) out_dir="$arg" ;;
    esac
done
case "$product" in
    server_side | client_side) ;;
    *) echo "package-release: PRODUCT must be server_side or client_side, not '$product'" >&2; exit 2 ;;
esac

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ -f "$build_dir/CMakeCache.txt" ]] || { echo "package-release: $build_dir is not a CMake build tree" >&2; exit 2; }

version="$(tr -d '[:space:]' <"$root/versions/$product")"
commons_version="$(tr -d '[:space:]' <"$root/versions/commons")"
system="$(uname -s | tr '[:upper:]' '[:lower:]')"
machine="$(uname -m)"
name="split-${product//_/-}-${version}-${system}-${machine}"
config="${CMAKE_BUILD_TYPE:-$(sed -n 's/^CMAKE_BUILD_TYPE:STRING=//p' "$build_dir/CMakeCache.txt")}"

stage="$(mktemp -d)"
trap 'rm -rf "$stage"' EXIT
prefix="$stage/$name"
components=(commons "$product")
if [[ "$with_openfeature" == 1 ]]; then components+=(openfeature); fi
for component in "${components[@]}"; do
    cmake --install "$build_dir" --prefix "$prefix" --component "$component" ${config:+--config "$config"} >/dev/null
done

# Nothing of the other product may ship in this archive.
other=client_side
[[ "$product" == client_side ]] && other=server_side
if [[ -e "$prefix/include/split/$other.hpp" || -e "$prefix/lib/cmake/split-${other//_/-}" ]]; then
    echo "package-release: the $product archive contains the $other product" >&2
    exit 1
fi

cat >"$prefix/MANIFEST.txt" <<MANIFEST
Harness FME C++ SDK, $product
split-${product//_/-}   $version
split-commons           $commons_version
build type              ${config:-unspecified}
platform                $system $machine
components              ${components[*]}
MANIFEST

mkdir -p "$out_dir"
out_dir="$(cd "$out_dir" && pwd)"
tar -C "$stage" -czf "$out_dir/$name.tar.gz" "$name"
(cd "$out_dir" && { sha256sum "$name.tar.gz" 2>/dev/null || shasum -a 256 "$name.tar.gz"; } >"$name.tar.gz.sha256")
echo "$out_dir/$name.tar.gz"
