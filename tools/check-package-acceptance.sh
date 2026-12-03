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

case "$(uname -s)" in
    Darwin) triplet=arm64-osx ;;
    Linux) triplet=x64-linux ;;
    *) echo "unsupported host: $(uname -s)" >&2; exit 2 ;;
esac

mkdir -p "$work/empty"
cat >"$work/main.cpp" <<'CPP'
#include <cstdio>
#include <split/client_side.hpp>
#include <split/server_side.hpp>

int main() {
    split::client_side::Config client_config;
    client_config.logger = [](split::LogLevel, const std::string&) {};
    auto client = split::client_side::SplitFactory::Create("", "device-1", client_config);
    split::server_side::Config server_config;
    server_config.split_file = "/nonexistent/package-acceptance.json";
    server_config.logger = [](split::LogLevel, const std::string&) {};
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
    grep -q 'not compatible' "$log"
}

build_combined() {
    local prefix_path="$1"
    cmake -S "$work" -B "$work/build" -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$prefix_path"
    cmake --build "$work/build" --parallel
    "$work/build/split_package_acceptance"
}

printf '== %s acceptance ==\n' "$method"
case "$method" in
archive)
    cmake -S "$root" -B "$work/build-sdk" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_LIBDIR=lib64
    install_libdir="$(sed -n 's/^CMAKE_INSTALL_LIBDIR:[^=]*=//p' "$work/build-sdk/CMakeCache.txt")"
    cmake --build "$work/build-sdk" --target split_commons split_client_side split_server_side --parallel
    for product in commons client_side server_side; do
        "$root/tools/package-release.sh" "$product" "$work/build-sdk" "$work/archives"
    done
    for product in client server; do
        product_version="$(tr -d '[:space:]' <"$root/versions/${product}_side")"
        archive="$work/archives/split-${product}-side-$product_version-$(uname -s | tr '[:upper:]' '[:lower:]')-$(uname -m).tar.gz"
        [[ -f "$archive" ]] || { echo "ERROR: missing $product archive: $archive" >&2; exit 1; }
        if tar -tzf "$archive" | grep -q 'libsplit_commons'; then
            echo "ERROR: $product archive contains commons" >&2
            exit 1
        fi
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
    client_pkg=$(grep '^Package folder ' "$work/client.log" | tail -1 | awk '{print $3}')
    server_pkg=$(grep '^Package folder ' "$work/server.log" | tail -1 | awk '{print $3}')
    for pkg in "$client_pkg" "$server_pkg"; do
        if find "$pkg" -name 'libsplit_commons*' -print -quit | grep -q .; then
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
        if find "$package_dir" -name 'libsplit_commons*' -print -quit | grep -q .; then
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
