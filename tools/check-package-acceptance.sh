#!/usr/bin/env bash
# Verify FME-22715 for one distribution method. The method is archive, conan, or vcpkg. Both products are
# checked for commons exclusion, one shared installation, and clear missing/incompatible dependency failures.
set -euo pipefail

method="${1:-}"
case "$method" in
    archive | conan | vcpkg) ;;
    *) echo "usage: $0 archive|conan|vcpkg" >&2; exit 2 ;;
esac

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
work="$(mktemp -d /tmp/split-package-acceptance.XXXXXX)"
original_commons="$(tr -d '[:space:]' <"$root/versions/commons")"
original_client="$(tr -d '[:space:]' <"$root/versions/client_side")"
original_server="$(tr -d '[:space:]' <"$root/versions/server_side")"
original_port_version="$(sed -n 's/^  "version": "\([^"]*\)",$/\1/p' "$root/packaging/vcpkg/ports/split-commons/vcpkg.json")"
# restore() writes this value back, so an unread version would blank the tracked file.
if [[ -z "$original_port_version" ]]; then
    rm -rf "$work"
    echo "ERROR: could not read the version from packaging/vcpkg/ports/split-commons/vcpkg.json" >&2
    exit 1
fi
restore() {
    status=$?
    trap - EXIT
    printf '%s\n' "$original_commons" >"$root/versions/commons"
    sed -i.bak 's/^  "version": ".*",$/  "version": "'"$original_port_version"'",/' "$root/packaging/vcpkg/ports/split-commons/vcpkg.json" && rm -f "$root/packaging/vcpkg/ports/split-commons/vcpkg.json.bak"
    if [[ "$status" -ne 0 ]]; then
        for log in "$work"/*.log; do
            [[ -f "$log" ]] || continue
            printf '\n--- %s ---\n' "$log" >&2
            tail -n 80 "$log" >&2 || true
        done
        printf 'ERROR: %s acceptance failed; logs preserved at %s\n' "$method" "$work" >&2
    else
        rm -rf "$work"
    fi
    exit "$status"
}
trap restore EXIT

if [[ -n "${VCPKG_DEFAULT_TRIPLET:-}" ]]; then
    triplet="$VCPKG_DEFAULT_TRIPLET"
else
    case "$(uname -s)-$(uname -m)" in
        Darwin-arm64) triplet=arm64-osx ;;
        Darwin-x86_64) triplet=x64-osx ;;
        Linux-aarch64 | Linux-arm64) triplet=arm64-linux ;;
        Linux-x86_64) triplet=x64-linux ;;
        *) echo "unsupported host: $(uname -s) $(uname -m)" >&2; exit 2 ;;
    esac
fi

mkdir -p "$work/empty"
cat >"$work/main.cpp" <<'CPP'
#include <cstdio>
#include <split/client_side.hpp>
#include <split/server_side.hpp>

int main() {
    split::client_side::Config client_config;
    client_config.set_logger([](split::LogLevel, const std::string&) {});
    auto client = split::client_side::SplitFactory::Create("", "device-1", client_config);
    split::server_side::Config server_config;
    server_config.set_split_file("/nonexistent/package-acceptance.json");
    server_config.set_logger([](split::LogLevel, const std::string&) {});
    auto server = split::server_side::SplitFactory::Create("localhost", server_config);
    const bool ok = client.client().GetTreatment("flag") == "control" &&
                    server.client().GetTreatment("user", "flag") == "control";
    client.Destroy();
    server.Destroy();
    std::puts(ok ? "ok" : "unexpected treatment");
    return ok ? 0 : 1;
}
CPP
cat >"$work/CMakeLists.txt" <<'CMAKE'
cmake_minimum_required(VERSION 3.24)
project(split_package_acceptance LANGUAGES CXX)
find_package(split-client-side CONFIG REQUIRED)
find_package(split-server-side CONFIG REQUIRED)
add_executable(split_package_acceptance main.cpp)
target_link_libraries(split_package_acceptance PRIVATE split::client_side split::server_side)
CMAKE

sample_for() {
    if [[ "$1" == client_side ]]; then
        printf '%s' "$root/examples/client-side-package-consumer"
    else
        printf '%s' "$root/examples/offline"
    fi
}

conan_package_dir() {
    local ref="$1"
    local listing="$work/${ref%%/*}-packages.json"
    conan list "$ref#*:*" --format=json >"$listing"
    local binary_ref
    binary_ref="$(python3 - "$ref" "$listing" <<'PY'
import json
import sys

ref, listing = sys.argv[1:]
with open(listing, encoding="utf-8") as stream:
    recipes = json.load(stream)["Local Cache"]
if len(recipes) != 1:
    raise SystemExit(f"expected one Conan recipe for {ref}, found {len(recipes)}")
revisions = next(iter(recipes.values()))["revisions"]
if len(revisions) != 1:
    raise SystemExit(f"expected one Conan recipe revision for {ref}, found {len(revisions)}")
recipe_revision, revision = next(iter(revisions.items()))
packages = revision.get("packages", {})
if len(packages) != 1:
    raise SystemExit(f"expected one Conan binary package for {ref}, found {len(packages)}")
print(f"{ref}#{recipe_revision}:{next(iter(packages))}")
PY
)"
    conan cache path "$binary_ref"
}

expect_missing() {
    local product="$1"
    local package_dir="$2"
    local log="$work/missing-$product.log"
    if cmake -S "$(sample_for "$product")" -B "$work/missing-$product" \
        "-Dsplit-${product//_/-}_DIR=$package_dir" "-DCMAKE_PREFIX_PATH=$work/empty" >"$log" 2>&1; then
        echo "ERROR: $product configured without commons" >&2
        exit 1
    fi
    grep -q 'split-commons' "$log"
}

expect_incompatible() {
    local product="$1"
    local package_dir="$2"
    local commons_dir="$3"
    local log="$work/incompatible-$product.log"
    if cmake -S "$(sample_for "$product")" -B "$work/incompatible-$product" \
        "-Dsplit-${product//_/-}_DIR=$package_dir" "-Dsplit-commons_DIR=$commons_dir" \
        "-DCMAKE_PREFIX_PATH=$work/empty" >"$log" 2>&1; then
        echo "ERROR: $product accepted incompatible commons" >&2
        exit 1
    fi
    if ! grep -q 'split-commons' "$log" || ! grep -q "$original_commons" "$log" || ! grep -q '9.9.9' "$log"; then
        echo "ERROR: $product did not report the requested and installed commons versions" >&2
        exit 1
    fi
}

build_combined() {
    local prefix_path="$1"
    local suffix="${2:-}"
    cmake -S "$work" -B "$work/build$suffix" -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$prefix_path"
    cmake --build "$work/build$suffix" --parallel
    "$work/build$suffix/split_package_acceptance"
}

require_archive_entry() {
    local archive="$1"
    local expected="$2"
    local contents="$3"
    if ! grep -q "$expected" <<<"$contents"; then
        printf 'ERROR: %s is missing expected path matching %s\n' "$archive" "$expected" >&2
        exit 1
    fi
}

printf '== %s acceptance ==\n' "$method"
case "$method" in
archive)
    cmake -S "$root" -B "$work/build-sdk" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_LIBDIR=lib
    install_libdir="$(sed -n 's/^CMAKE_INSTALL_LIBDIR:[^=]*=//p' "$work/build-sdk/CMakeCache.txt")"
    cmake --build "$work/build-sdk" --target split_commons split_client_side split_server_side --parallel
    for product in commons client_side server_side; do
        "$root/tools/package-release.sh" "$product" "$work/build-sdk" "$work/archives"
    done
    commons_archive="$work/archives/split-commons-$original_commons-$(uname -s | tr '[:upper:]' '[:lower:]')-$(uname -m).tar.gz"
    [[ -f "$commons_archive" ]] || { echo "ERROR: missing commons archive: $commons_archive" >&2; exit 1; }
    commons_contents="$(tar -tzf "$commons_archive")"
    require_archive_entry "$commons_archive" '/share/doc/split-sdk/changelogs/commons.md$' "$commons_contents"
    require_archive_entry "$commons_archive" '/share/doc/split-sdk/LICENSE$' "$commons_contents"
    require_archive_entry "$commons_archive" '/share/doc/split-sdk/third-party/THIRD-PARTY.txt$' "$commons_contents"
    for product in client server; do
        product_version="$(tr -d '[:space:]' <"$root/versions/${product}_side")"
        archive="$work/archives/split-${product}-side-$product_version-$(uname -s | tr '[:upper:]' '[:lower:]')-$(uname -m).tar.gz"
        [[ -f "$archive" ]] || { echo "ERROR: missing $product archive: $archive" >&2; exit 1; }
        archive_contents="$(tar -tzf "$archive")"
        if grep -q 'libsplit_commons' <<<"$archive_contents"; then
            echo "ERROR: $product archive contains commons" >&2
            exit 1
        fi
        require_archive_entry "$archive" '/share/doc/split-sdk/LICENSE$' "$archive_contents"
        require_archive_entry "$archive" '/share/doc/split-sdk/third-party/THIRD-PARTY.txt$' "$archive_contents"
        if [[ "$product" == server ]] && grep -q 'libhiredis' <<<"$archive_contents"; then
            require_archive_entry "$archive" '/share/doc/split-sdk/third-party/hiredis/COPYING$' "$archive_contents"
        fi
    done
    cmake -S "$root" -B "$work/build-absolute-libdir" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_LIBDIR="$work/absolute-lib"
    if "$root/tools/package-release.sh" commons "$work/build-absolute-libdir" "$work/absolute-archives" \
        >"$work/absolute-libdir.log" 2>&1; then
        echo "ERROR: package-release accepted an absolute CMAKE_INSTALL_LIBDIR" >&2
        exit 1
    fi
    grep -q 'CMAKE_INSTALL_LIBDIR must be relative' "$work/absolute-libdir.log"
    cmake -S "$root" -B "$work/build-escape-libdir" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_LIBDIR=../lib
    if "$root/tools/package-release.sh" commons "$work/build-escape-libdir" "$work/escape-libdir-archives" \
        >"$work/escape-libdir.log" 2>&1; then
        echo "ERROR: package-release accepted a CMAKE_INSTALL_LIBDIR that escapes the prefix" >&2
        exit 1
    fi
    grep -q 'CMAKE_INSTALL_LIBDIR must stay inside' "$work/escape-libdir.log"
    cmake -S "$root" -B "$work/build-escape-includedir" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_INCLUDEDIR=../include
    if "$root/tools/package-release.sh" commons "$work/build-escape-includedir" "$work/escape-includedir-archives" \
        >"$work/escape-includedir.log" 2>&1; then
        echo "ERROR: package-release accepted a CMAKE_INSTALL_INCLUDEDIR that escapes the prefix" >&2
        exit 1
    fi
    grep -q 'CMAKE_INSTALL_INCLUDEDIR must stay inside' "$work/escape-includedir.log"
    cmake -S "$root" -B "$work/build-escape-bindir" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_BINDIR=../bin
    if "$root/tools/package-release.sh" commons "$work/build-escape-bindir" "$work/escape-bindir-archives" \
        >"$work/escape-bindir.log" 2>&1; then
        echo "ERROR: package-release accepted a CMAKE_INSTALL_BINDIR that escapes the prefix" >&2
        exit 1
    fi
    grep -q 'CMAKE_INSTALL_BINDIR must stay inside' "$work/escape-bindir.log"
    cmake -S "$root" -B "$work/build-lib64" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_LIBDIR=lib64
    cmake --build "$work/build-lib64" --target split_commons split_client_side split_server_side --parallel
    for product in commons client_side server_side; do
        "$root/tools/package-release.sh" "$product" "$work/build-lib64" "$work/lib64-archives"
    done
    for product in client server; do
        product_version="$(tr -d '[:space:]' <"$root/versions/${product}_side")"
        package="split-${product}-side"
        archive="$work/lib64-archives/$package-$product_version-$(uname -s | tr '[:upper:]' '[:lower:]')-$(uname -m).tar.gz"
        [[ -f "$archive" ]] || { echo "ERROR: missing lib64 $product archive: $archive" >&2; exit 1; }
        archive_contents="$(tar -tzf "$archive")"
        require_archive_entry "$archive" "/lib64/cmake/$package/$package-config.cmake$" "$archive_contents"
    done
    cmake -S "$root" -B "$work/build-custom-dataroot" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_DATAROOTDIR=data -DCMAKE_INSTALL_INCLUDEDIR=headers -DSPLIT_BUILD_TESTS=OFF
    cmake --build "$work/build-custom-dataroot" --target split_commons split_client_side split_server_side --parallel
    for product in commons client_side server_side; do
        "$root/tools/package-release.sh" "$product" "$work/build-custom-dataroot" "$work/dataroot-archives"
    done
    server_version="$(tr -d '[:space:]' <"$root/versions/server_side")"
    archive="$work/dataroot-archives/split-server-side-$server_version-$(uname -s | tr '[:upper:]' '[:lower:]')-$(uname -m).tar.gz"
    archive_contents="$(tar -tzf "$archive")"
    grep -q '/data/doc/split-sdk/LICENSE$' <<<"$archive_contents"
    grep -q '/data/doc/split-sdk/third-party/THIRD-PARTY.txt$' <<<"$archive_contents"
    mkdir -p "$work/dataroot-prefixes"
    for archive in "$work"/dataroot-archives/*.tar.gz; do tar -C "$work/dataroot-prefixes" -xzf "$archive"; done
    commons_prefix=$(find "$work/dataroot-prefixes" -mindepth 1 -maxdepth 1 -type d -name 'split-commons-*' -print -quit)
    client_prefix=$(find "$work/dataroot-prefixes" -mindepth 1 -maxdepth 1 -type d -name 'split-client-side-*' -print -quit)
    server_prefix=$(find "$work/dataroot-prefixes" -mindepth 1 -maxdepth 1 -type d -name 'split-server-side-*' -print -quit)
    build_combined "$commons_prefix;$client_prefix;$server_prefix" -custom-layout
    cmake -S "$root" -B "$work/build-absolute-dataroot" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_DATAROOTDIR="$work/absolute-data"
    if "$root/tools/package-release.sh" commons "$work/build-absolute-dataroot" "$work/absolute-dataroot-archives" \
        >"$work/absolute-dataroot.log" 2>&1; then
        echo "ERROR: package-release accepted an absolute CMAKE_INSTALL_DATAROOTDIR" >&2
        exit 1
    fi
    grep -q 'CMAKE_INSTALL_DATAROOTDIR must be relative' "$work/absolute-dataroot.log"
    cmake -S "$root" -B "$work/build-dataroot" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_DATAROOTDIR=share/runtime
    cmake --build "$work/build-dataroot" --target split_commons --parallel
    "$root/tools/package-release.sh" commons "$work/build-dataroot" "$work/nested-dataroot-archives"
    dataroot_archive="$(find "$work/nested-dataroot-archives" -name 'split-commons-*.tar.gz' -print -quit)"
    dataroot_contents="$(tar -tzf "$dataroot_archive")"
    require_archive_entry "$dataroot_archive" '/share/runtime/doc/split-sdk/LICENSE$' "$dataroot_contents"
    cmake -S "$root" -B "$work/build-escaping-dataroot" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_DATAROOTDIR=../share
    if "$root/tools/package-release.sh" commons "$work/build-escaping-dataroot" "$work/escaping-dataroot-archives" \
        >"$work/escaping-dataroot.log" 2>&1; then
        echo "ERROR: package-release accepted a CMAKE_INSTALL_DATAROOTDIR that escapes the prefix" >&2
        exit 1
    fi
    grep -q 'CMAKE_INSTALL_DATAROOTDIR must stay inside' "$work/escaping-dataroot.log"
    for variable in CMAKE_INSTALL_LIBDIR CMAKE_INSTALL_INCLUDEDIR; do
        slug=$(printf '%s' "$variable" | tr '[:upper:]_' '[:lower:]-')
        cmake -S "$root" -B "$work/build-absolute-$slug" -G Ninja -DCMAKE_BUILD_TYPE=Release \
            -D"$variable"="$work/absolute-$slug"
        if "$root/tools/package-release.sh" commons "$work/build-absolute-$slug" "$work/absolute-$slug-archives" \
            >"$work/absolute-$slug.log" 2>&1; then
            echo "ERROR: package-release accepted an absolute $variable" >&2
            exit 1
        fi
        grep -q "$variable must be relative" "$work/absolute-$slug.log"
        cmake -S "$root" -B "$work/build-escaping-$slug" -G Ninja -DCMAKE_BUILD_TYPE=Release \
            -D"$variable"=../escaped
        if "$root/tools/package-release.sh" commons "$work/build-escaping-$slug" "$work/escaping-$slug-archives" \
            >"$work/escaping-$slug.log" 2>&1; then
            echo "ERROR: package-release accepted a $variable that escapes the prefix" >&2
            exit 1
        fi
        grep -q "$variable must stay inside" "$work/escaping-$slug.log"
    done
    mkdir -p "$work/prefixes"
    for archive in "$work"/archives/*.tar.gz; do tar -C "$work/prefixes" -xzf "$archive"; done
    commons_prefix=$(find "$work/prefixes" -mindepth 1 -maxdepth 1 -type d -name 'split-commons-*' -print -quit)
    client_prefix=$(find "$work/prefixes" -mindepth 1 -maxdepth 1 -type d -name 'split-client-side-*' -print -quit)
    server_prefix=$(find "$work/prefixes" -mindepth 1 -maxdepth 1 -type d -name 'split-server-side-*' -print -quit)
    build_combined "$commons_prefix;$client_prefix;$server_prefix"
    expect_missing client_side "$client_prefix/$install_libdir/cmake/split-client-side"
    expect_missing server_side "$server_prefix/$install_libdir/cmake/split-server-side"

    printf '9.9.9\n' >"$root/versions/commons"
    cmake -S "$root" -B "$work/build-incompatible" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_LIBDIR="$install_libdir" -DSPLIT_CLIENT_SIDE=OFF -DSPLIT_SERVER_SIDE=OFF -DSPLIT_BUILD_TESTS=OFF
    cmake --build "$work/build-incompatible" --target split_commons --parallel
    "$root/tools/package-release.sh" commons "$work/build-incompatible" "$work/incompatible-archives"
    mkdir -p "$work/incompatible-prefix"
    for archive in "$work"/incompatible-archives/*.tar.gz; do tar -C "$work/incompatible-prefix" -xzf "$archive"; done
    incompatible_prefix=$(find "$work/incompatible-prefix" -mindepth 1 -maxdepth 1 -type d -name 'split-commons-*' -print -quit)
    expect_incompatible client_side "$client_prefix/$install_libdir/cmake/split-client-side" "$incompatible_prefix/$install_libdir/cmake/split-commons"
    expect_incompatible server_side "$server_prefix/$install_libdir/cmake/split-server-side" "$incompatible_prefix/$install_libdir/cmake/split-commons"
    printf '%s\n' "$original_commons" >"$root/versions/commons"
    ;;
conan)
    export CONAN_HOME="$work/conan-home"
    conan profile detect
    conan create "$root/packaging/conan/commons" --build=missing >"$work/commons.log" 2>&1
    conan create "$root/packaging/conan/client_side" --build=missing >"$work/client.log" 2>&1
    conan create "$root/packaging/conan/server_side" --build=missing >"$work/server.log" 2>&1
    client_pkg="$(conan_package_dir "split-client-side/$original_client")"
    server_pkg="$(conan_package_dir "split-server-side/$original_server")"
    for pkg in "$client_pkg" "$server_pkg"; do
        [[ -d "$pkg" ]] || { echo "ERROR: Conan package directory missing: $pkg" >&2; exit 1; }
        commons_files="$(find "$pkg" -name 'libsplit_commons*' -print -quit)"
        if [[ -n "$commons_files" ]]; then
            echo "ERROR: private commons found in $pkg" >&2
            exit 1
        fi
    done
    cat >"$work/conanfile.txt" <<EOF
[requires]
split-client-side/$original_client
split-server-side/$original_server

[generators]
CMakeDeps
CMakeToolchain
EOF
    conan install "$work" --build=missing --output-folder="$work/build"
    cmake -S "$work" -B "$work/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$work/build/conan_toolchain.cmake"
    cmake --build "$work/build" --parallel
    "$work/build/split_package_acceptance"

    printf '9.9.9\n' >"$root/versions/commons"
    conan create "$root/packaging/conan/commons" --build=missing >"$work/incompatible.log" 2>&1
    for product in client server; do
        product_version="$(tr -d '[:space:]' <"$root/versions/${product}_side")"
        if conan graph info --requires="split-${product}-side/$product_version" --requires=split-commons/9.9.9 >"$work/conflict-$product.log" 2>&1; then
            echo "ERROR: $product accepted split-commons 9.9.9" >&2
            exit 1
        fi
        grep -q 'Version conflict' "$work/conflict-$product.log"
    done
    printf '%s\n' "$original_commons" >"$root/versions/commons"
    ;;
vcpkg)
    vcpkg_root="${VCPKG_ROOT:-$(cd "$(dirname "$(command -v vcpkg)")" && pwd)}"
    install_root="$work/vcpkg-installed"
    vcpkg install split-client-side split-server-side \
        --overlay-ports="$root/packaging/vcpkg/ports" --x-install-root="$install_root"
    for product in client-side server-side; do
        package_dir="$vcpkg_root/packages/split-${product}_$triplet"
        [[ -d "$package_dir" ]] || { echo "ERROR: vcpkg package directory missing: $package_dir" >&2; exit 1; }
        commons_files="$(find "$package_dir" -name 'libsplit_commons*' -print -quit)"
        if [[ -n "$commons_files" ]]; then
            echo "ERROR: private commons found in $package_dir" >&2
            exit 1
        fi
    done
    build_combined "$install_root/$triplet"
    expect_missing client_side "$install_root/$triplet/share/split-client-side"
    expect_missing server_side "$install_root/$triplet/share/split-server-side"

    printf '9.9.9\n' >"$root/versions/commons"
    sed -i.bak 's/^  "version": ".*",$/  "version": "9.9.9",/' "$root/packaging/vcpkg/ports/split-commons/vcpkg.json" && rm -f "$root/packaging/vcpkg/ports/split-commons/vcpkg.json.bak"
    incompatible_root="$work/vcpkg-incompatible"
    vcpkg install split-commons \
        --overlay-ports="$root/packaging/vcpkg/ports" --x-install-root="$incompatible_root"
    expect_incompatible client_side "$install_root/$triplet/share/split-client-side" "$incompatible_root/$triplet/share/split-commons"
    expect_incompatible server_side "$install_root/$triplet/share/split-server-side" "$incompatible_root/$triplet/share/split-commons"
    printf '%s\n' "$original_commons" >"$root/versions/commons"
    sed -i.bak 's/^  "version": ".*",$/  "version": "'"$original_port_version"'",/' "$root/packaging/vcpkg/ports/split-commons/vcpkg.json" && rm -f "$root/packaging/vcpkg/ports/split-commons/vcpkg.json.bak"
    ;;
esac
printf 'PASS: %s packaging acceptance\n' "$method"
