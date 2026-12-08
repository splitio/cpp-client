#!/usr/bin/env bash
# Build a commons-only release archive and consume it without either product. EXPECTED_TAG is optional; release CI
# passes the pushed tag so it cannot publish an archive whose version differs from versions/commons.
#
#   tools/check-commons-release.sh [OUT_DIR] [EXPECTED_TAG]
set -euo pipefail

usage() {
    sed -n '2,5p' "$0" | sed 's/^# \{0,1\}//'
    exit 2
}

[[ "$#" -le 2 ]] || usage
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
out_dir="${1:-dist}"
expected_tag="${2:-}"
version="$(tr -d '[:space:]' <"$root/versions/commons")"
vcpkg_manifest="$root/packaging/vcpkg/ports/split-commons/vcpkg.json"
vcpkg_version="$(sed -n 's/^  "version": "\([^"]*\)",$/\1/p' "$vcpkg_manifest")"
if [[ "$vcpkg_version" != "$version" ]]; then
    echo "check-commons-release: $vcpkg_manifest has version '$vcpkg_version', expected '$version' from versions/commons" >&2
    exit 1
fi
if [[ -n "$expected_tag" && "$expected_tag" != "split-commons-v$version" ]]; then
    echo "check-commons-release: tag '$expected_tag' does not match split-commons-v$version" >&2
    exit 1
fi
if ! awk '$1 == "##" && $2 == version { found = 1; exit } END { if (!found) exit 1 }' \
    version="$version" "$root/changelogs/commons.md"; then
    echo "check-commons-release: changelogs/commons.md has no section for $version" >&2
    exit 1
fi

work="$(mktemp -d /tmp/split-commons-release.XXXXXX)"
trap 'rm -rf "$work"' EXIT
cmake -S "$root" -B "$work/build" -DCMAKE_BUILD_TYPE=Release \
    -DSPLIT_SERVER_SIDE=OFF -DSPLIT_CLIENT_SIDE=OFF -DSPLIT_BUILD_TESTS=OFF
cmake --build "$work/build" --target split_commons --parallel
archive="$("$root/tools/package-release.sh" commons "$work/build" "$out_dir")"

contents="$(tar -tzf "$archive")"
if ! grep -q '/share/doc/split-sdk/changelogs/commons.md$' <<<"$contents"; then
    echo "check-commons-release: the archive is missing share/doc/split-sdk/changelogs/commons.md" >&2
    exit 1
fi
if ! grep -q '/split-commons-config-version.cmake$' <<<"$contents"; then
    echo "check-commons-release: the archive is missing split-commons-config-version.cmake" >&2
    exit 1
fi
if grep -Eq '/(libsplit_(server|client)_side|include/split/(server|client)_side)' <<<"$contents"; then
    echo "check-commons-release: the commons archive contains a product" >&2
    exit 1
fi

tar -C "$work" -xzf "$archive"
commons_prefix="$work/$(basename "${archive%.tar.gz}")"
install_libdir="$(sed -n 's/^CMAKE_INSTALL_LIBDIR:[^=]*=//p' "$work/build/CMakeCache.txt")"
install_libdir="${install_libdir:-lib}"
package_dir="$commons_prefix/$install_libdir/cmake/split-commons"
[[ -f "$package_dir/split-commons-config.cmake" ]] || {
    echo "check-commons-release: the archive has no split-commons CMake package" >&2
    exit 1
}

mkdir -p "$work/consumer"
cat >"$work/consumer/CMakeLists.txt" <<'CMAKE'
cmake_minimum_required(VERSION 3.24)
project(split_commons_release_consumer LANGUAGES CXX)
find_package(split-commons CONFIG REQUIRED)
add_executable(split_commons_release_consumer main.cpp)
target_compile_features(split_commons_release_consumer PRIVATE cxx_std_17)
target_link_libraries(split_commons_release_consumer PRIVATE split::commons)
CMAKE
cat >"$work/consumer/main.cpp" <<'CPP'
#include <cstdio>
#include <split/version.hpp>

int main() {
    std::printf("split-commons %s\n", split::CommonsVersion());
    return 0;
}
CPP
cmake -S "$work/consumer" -B "$work/consumer-build" -DCMAKE_BUILD_TYPE=Release \
    "-DCMAKE_PREFIX_PATH=$commons_prefix" "-Dsplit-commons_DIR=$package_dir"
cmake --build "$work/consumer-build" --parallel
output="$("$work/consumer-build/split_commons_release_consumer")"
[[ "$output" == "split-commons $version" ]] || {
    echo "check-commons-release: consumer reported '$output', expected 'split-commons $version'" >&2
    exit 1
}
printf 'PASS: standalone commons release\n%s\n' "$archive"
