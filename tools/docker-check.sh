#!/usr/bin/env bash
# Builds and tests the SDK on Linux in a container, to check a compiler or C++ standard that the
# development machine does not have. The repository is mounted read-only; nothing is written to it.
#
#   tools/docker-check.sh [IMAGE [CXX_STANDARD [SANITIZER [COMPILER]]]]
#
#   tools/docker-check.sh ubuntu:22.04 20 address   GCC 11, C++20, AddressSanitizer (as CI does)
#   tools/docker-check.sh ubuntu:24.04 17 thread clang   Clang, C++17, ThreadSanitizer (as CI does)
#   tools/docker-check.sh ubuntu:24.04 17 ""        GCC 13, C++17, no sanitizer
#
# The image must be Debian or Ubuntu based; COMPILER is gcc (default) or clang, in the
# distribution's default version (GCC 11 on Ubuntu 22.04, GCC 13 on Ubuntu 24.04). Takes several minutes: it installs packages and
# fetches the pinned dependencies inside the container.
set -euo pipefail

cd "$(dirname "$0")/.."

IMAGE="${1:-ubuntu:22.04}"
STD="${2:-17}"
SANITIZER="${3-address}"
COMPILER="${4:-gcc}"
if [ "$COMPILER" = clang ]; then CC=clang CXX=clang++; EXTRA=clang; else CC=gcc CXX=g++; EXTRA=; fi

# The host's native architecture by default. DOCKER_PLATFORM=linux/amd64 runs it emulated instead (slow;
# ThreadSanitizer does not work, and the compiler can crash). To get through that, BUILD_JOBS=2 lowers the
# parallelism, BUILD_VOLUME=name keeps the build directory in a named Docker volume so a retry resumes where the
# crash happened, and BUILD_RETRIES=N repeats the build up to N times.
# The default seccomp profile blocks `personality`, which ThreadSanitizer needs at startup.
docker run --rm --security-opt seccomp=unconfined --platform "${DOCKER_PLATFORM:-linux/$(docker version --format '{{.Server.Arch}}')}" -v "$PWD":/src:ro ${BUILD_VOLUME:+-v "$BUILD_VOLUME":/build} "$IMAGE" bash -euo pipefail -c "
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -qq
    apt-get install -y -qq build-essential git ca-certificates ninja-build python3-pip \
        libcurl4-openssl-dev zlib1g-dev $EXTRA >/dev/null
    # The distribution's CMake can be older than the 3.24 the project needs.
    PIP_BREAK_SYSTEM_PACKAGES=1 pip3 install -q 'cmake>=3.24'
    cmake --version | head -1
    export CC=$CC CXX=$CXX
    $CXX --version | head -1
    cmake -S /src -B /build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSPLIT_WARNINGS_AS_ERRORS=ON \
        -DSPLIT_SANITIZER='$SANITIZER' -DCMAKE_CXX_STANDARD=$STD >/dev/null
    for attempt in \$(seq 1 ${BUILD_RETRIES:-1}); do
        if cmake --build /build ${BUILD_JOBS:+-j$BUILD_JOBS}; then break; fi
        [ \$attempt -lt ${BUILD_RETRIES:-1} ] || exit 1
    done
    ctest --test-dir /build --output-on-failure --no-tests=error
"
