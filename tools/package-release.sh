#!/usr/bin/env bash
# Makes a release archive containing exactly one component: commons, server_side, or client_side. Product
# archives do not carry split-commons. Install the commons and product archives separately and expose both
# prefixes through CMAKE_PREFIX_PATH.
#
#   tools/package-release.sh PRODUCT BUILD_DIR [OUT_DIR] [--with-openfeature]
#
# PRODUCT is commons, server_side, or client_side. BUILD_DIR is a configured and built tree (cmake --build).
# OUT_DIR defaults to dist/. --with-openfeature is valid only with commons. The archive is
# OUT_DIR/split-<product>-<version>-<system>-<machine>.tar.gz with a .sha256 next to it; it unpacks into a
# directory of the same name that is a CMake prefix.
#
#   cmake -S consumer -B build -DCMAKE_PREFIX_PATH="/path/to/split-commons-<version>-...;/path/to/split-server-side-<version>-..."
#   (find_package(split-server-side CONFIG REQUIRED), link split::server_side)
set -euo pipefail

usage() {
    sed -n '2,14p' "$0" | sed 's/^# \{0,1\}//'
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
    commons | server_side | client_side) ;;
    *) echo "package-release: PRODUCT must be commons, server_side, or client_side, not '$product'" >&2; exit 2 ;;
esac
if [[ "$with_openfeature" == 1 && "$product" != "commons" ]]; then
    echo "package-release: --with-openfeature is valid only with the commons product" >&2
    exit 2
fi

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
[[ -f "$build_dir/CMakeCache.txt" ]] || { echo "package-release: $build_dir is not a CMake build tree" >&2; exit 2; }

version="$(tr -d '[:space:]' <"$root/versions/$product")"
commons_version="$(tr -d '[:space:]' <"$root/versions/commons")"
system="$(uname -s | tr '[:upper:]' '[:lower:]')"
machine="$(uname -m)"
name="split-${product//_/-}-${version}-${system}-${machine}"
config="${CMAKE_BUILD_TYPE:-$(sed -n 's/^CMAKE_BUILD_TYPE:STRING=//p' "$build_dir/CMakeCache.txt")}"
install_libdir="$(sed -n 's/^CMAKE_INSTALL_LIBDIR:[^=]*=//p' "$build_dir/CMakeCache.txt")"
install_libdir="${install_libdir:-lib}"
if [[ "$install_libdir" == /* ]]; then
    echo "package-release: CMAKE_INSTALL_LIBDIR must be relative to the install prefix, not '$install_libdir'" >&2
    exit 2
fi
install_dataroot="$(sed -n 's/^CMAKE_INSTALL_DATAROOTDIR:[^=]*=//p' "$build_dir/CMakeCache.txt")"
install_dataroot="${install_dataroot:-share}"
if [[ "$install_dataroot" == /* ]]; then
    echo "package-release: CMAKE_INSTALL_DATAROOTDIR must be relative to the install prefix, not '$install_dataroot'" >&2
    exit 2
fi

stage="$(mktemp -d)"
trap 'rm -rf "$stage"' EXIT
prefix="$stage/$name"
package_root="$prefix/$install_libdir/cmake"
components=("$product")
if [[ "$with_openfeature" == 1 ]]; then components+=(openfeature); fi
for component in "${components[@]}"; do
    cmake --install "$build_dir" --prefix "$prefix" --component "$component" ${config:+--config "$config"} >/dev/null
done

notice_root="$prefix/$install_dataroot/doc/split-sdk"
[[ -f "$notice_root/LICENSE" ]] || { echo "package-release: missing LICENSE in the $product archive" >&2; exit 1; }
[[ -f "$notice_root/third-party/THIRD-PARTY.txt" ]] || {
    echo "package-release: missing third-party notices in the $product archive" >&2
    exit 1
}

# Only the selected component may ship in this archive.
for other in commons server_side client_side; do
    [[ "$other" == "$product" ]] && continue
    if [[ -e "$package_root/split-${other//_/-}" ]]; then
        echo "package-release: the $product archive contains the $other component" >&2
        exit 1
    fi
done
if [[ "$product" != "commons" ]] && compgen -G "$prefix/$install_libdir/libsplit_commons*" >/dev/null; then
    echo "package-release: the $product archive contains a bundled split-commons library" >&2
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
if [[ "$product" != "commons" ]]; then
    printf '%s\n' "requires split-commons $commons_version (installed separately)" >>"$prefix/MANIFEST.txt"
fi

mkdir -p "$out_dir"
out_dir="$(cd "$out_dir" && pwd)"
archive="$out_dir/$name.tar.gz"
if [[ -e "$archive" ]]; then
    echo "package-release: $archive already exists; choose another OUT_DIR" >&2
    exit 1
fi
tar -C "$stage" -czf "$archive" "$name"
(cd "$out_dir" && { sha256sum "$name.tar.gz" 2>/dev/null || shasum -a 256 "$name.tar.gz"; } >"$name.tar.gz.sha256")
echo "$out_dir/$name.tar.gz"
