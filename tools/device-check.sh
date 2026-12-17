#!/usr/bin/env bash
# Builds the lean device profile (C++20, MinSizeRel, no Redis) in a fresh container, runs the unit
# tests and conformance suite, and reports library sizes.
#
#   tools/device-check.sh IMAGE PLATFORM CONFORMANCE_DIR
#   tools/device-check.sh gcc:11 linux/arm64 ../rust-client/conformance
#   tools/device-check.sh ubuntu:24.04 linux/amd64 ../rust-client/conformance
#
# The source tree is mounted read-only and copied inside the container, so nothing is written to
# it. Requires Docker with network access (the container installs packages and fetches pinned
# dependencies). A linux/amd64 run on an arm64 host is emulated and slow.
set -euo pipefail

image=${1:?image, e.g. gcc:11 or ubuntu:24.04}
platform=${2:?platform, e.g. linux/arm64 or linux/amd64}
conf=${3:?path to the conformance suite (rust-client/conformance)}
src=$(cd "$(dirname "$0")/.." && pwd)
conf=$(cd "$conf" && pwd)

docker run --rm --platform "$platform" \
    -v "$src":/src:ro -v "$conf":/conformance:ro \
    "$image" bash -euo pipefail -c '
export DEBIAN_FRONTEND=noninteractive
# Debian 11 (the gcc:11 image) is end of life; its packages live on archive.debian.org.
if grep -q bullseye /etc/os-release; then
    printf "deb http://archive.debian.org/debian bullseye main\ndeb http://archive.debian.org/debian-security bullseye-security main\n" > /etc/apt/sources.list
    rm -f /etc/apt/sources.list.d/*
    echo "Acquire::Check-Valid-Until false;" > /etc/apt/apt.conf.d/99archive
fi
apt-get update -qq
apt-get install -y -qq --no-install-recommends ca-certificates curl git xz-utils ninja-build \
    libcurl4-openssl-dev zlib1g-dev $(command -v g++ >/dev/null || echo g++) >/dev/null
if ! cmake --version 2>/dev/null | grep -qE "version 3\.(2[4-9]|[3-9][0-9])"; then
    arch=$(uname -m)
    curl -fsSL "https://github.com/Kitware/CMake/releases/download/v3.28.3/cmake-3.28.3-linux-${arch}.tar.gz" | tar -xz -C /opt
    export PATH=/opt/cmake-3.28.3-linux-${arch}/bin:$PATH
fi
echo "== toolchain"; g++ --version | head -1; cmake --version | head -1; curl-config --version
mkdir /work && cd /src && tar --exclude="./build*" --exclude=./.git -cf - . | tar -xf - -C /work
cd /work
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_CXX_STANDARD=20 \
    -DSPLIT_DEVICE_PROFILE=ON -DSPLIT_CONFORMANCE_DIR=/conformance -DSPLIT_REQUIRE_CONFORMANCE=ON \
    -DSPLIT_WARNINGS_AS_ERRORS=ON
cmake --build build
echo "== ctest"; ctest --test-dir build --output-on-failure
echo "== totals"
./build/split_tests | tail -1
./build/split_conformance /conformance | tail -1
echo "== sizes (bytes)"
for lib in commons server_side client_side; do
    ls -l build/libsplit_$lib.a | awk "{print \$5, \$9}"
    strip --strip-unneeded -o /tmp/libsplit_$lib.a build/libsplit_$lib.a 2>/dev/null && ls -l /tmp/libsplit_$lib.a | awk "{print \$5, \"stripped\", \$9}"
done
cmake -S . -B build-shared -G Ninja -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_CXX_STANDARD=20 \
    -DSPLIT_DEVICE_PROFILE=ON -DBUILD_SHARED_LIBS=ON -DSPLIT_BUILD_TESTS=OFF >/dev/null
cmake --build build-shared --target split_commons split_client_side
for lib in commons client_side; do
    so=$(ls build-shared/libsplit_$lib.so* | head -1)
    strip --strip-unneeded -o /tmp/split_$lib.so "$so" && ls -l /tmp/split_$lib.so | awk "{print \$5, \"shared, stripped\"}"
done
echo "== DEVICE-CHECK-OK"
'
