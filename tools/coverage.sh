#!/usr/bin/env bash
# Line and branch coverage of src/ from the unit tests and the conformance suite, in a container (GCC
# --coverage, gcovr). The repository is mounted read-only; the reports are written to OUT_DIR on the host.
#
#   [DEVICE=1] tools/coverage.sh [OUT_DIR [IMAGE]]
#
# DEVICE=1 builds with -DSPLIT_DEVICE_PROFILE=ON (no Redis), the configuration a device ships.
#
# Defaults: $HOME/.cache/split-coverage, ubuntu:24.04. Writes summary.txt (per file), summary.json and
# an HTML report. Does not fail on low coverage: it shows where tests do not reach, it is not a gate yet.
set -euo pipefail

cd "$(dirname "$0")/.."

OUT="${1:-$HOME/.cache/split-coverage}"
IMAGE="${2:-ubuntu:24.04}"
# The shared conformance suite (cases/ and vectors/), as for the normal build.
CONFORMANCE="${SPLIT_CONFORMANCE_DIR:-$PWD/../../later-add/rust-client/conformance}"
CMAKE_EXTRA=""
if [ "${DEVICE:-0}" = 1 ]; then CMAKE_EXTRA="-DSPLIT_DEVICE_PROFILE=ON"; fi
mkdir -p "$OUT"

docker run --rm -e CMAKE_EXTRA="$CMAKE_EXTRA" --platform "linux/$(docker version --format '{{.Server.Arch}}')" \
    -v "$PWD":/src:ro -v "$OUT":/out -v "$CONFORMANCE":/conf:ro "$IMAGE" bash -euo pipefail -c '
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -qq
    apt-get install -y -qq build-essential git ca-certificates ninja-build python3-pip \
        libcurl4-openssl-dev zlib1g-dev >/dev/null
    PIP_BREAK_SYSTEM_PACKAGES=1 pip3 install -q "cmake>=3.24" gcovr
    # gcov needs to write beside the sources, so work on a copy (without the build directories).
    mkdir -p /work/src && tar -C /src --exclude="./build*" --exclude=./.git -cf - . | tar -C /work/src -xf -
    cmake -S /work/src -B /work/build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSPLIT_CONFORMANCE_DIR=/conf -DSPLIT_REQUIRE_CONFORMANCE=ON $CMAKE_EXTRA \
        -DCMAKE_CXX_FLAGS="--coverage -O0 -fprofile-update=atomic" -DCMAKE_EXE_LINKER_FLAGS="--coverage" >/dev/null
    cmake --build /work/build
    ctest --test-dir /work/build --output-on-failure --no-tests=error || true
    cd /work/src
    gcovr --root . --object-directory /work/build --gcov-ignore-errors=no_working_dir_found --gcov-ignore-parse-errors=negative_hits.warn_once_per_file --filter "src/" --exclude "src/core/unicode_tables.cpp" \
        --txt /out/summary.txt --json-summary /out/summary.json --html-details /out/index.html \
        --print-summary 2>&1 | tail -8
'
