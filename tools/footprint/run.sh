#!/usr/bin/env bash
# Measures the client-side SDK's resident memory and thread count for several flag counts, against a
# fake service on localhost. Linux only (the probe reads /proc/self/status).
#
#   tools/footprint/run.sh BUILD_DIR [FLAG_COUNT...]
#
# BUILD_DIR holds a built libsplit_client_side.a and libsplit_commons.a, ideally the device profile in MinSizeRel:
#   cmake -S . -B build-device -G Ninja -DCMAKE_BUILD_TYPE=MinSizeRel -DSPLIT_DEVICE_PROFILE=ON \
#         -DSPLIT_BUILD_TESTS=OFF && cmake --build build-device --target split_client_side
# FLAG_COUNT defaults to 100 1000 5000. To check a memory budget, run it under a limit, for example
# `docker run --memory 64m ...` or a cgroup.
#
# The flags are synthetic (see fake_service.py, about 1.4 kB of JSON each), so the numbers show how
# memory scales, not what a customer's real flags cost. Measure with their flags before quoting a size.
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
build=$(cd "${1:?build directory}" && pwd)
shift || true
counts=("$@")
[ ${#counts[@]} -gt 0 ] || counts=(100 1000 5000)

probe=$(mktemp -d)/probe
pcre=$(find "$build" -name 'libpcre2-8.a' | head -1)
${CXX:-g++} -std=c++20 -O2 -I"$repo/include" "$here/probe.cpp" "$build/libsplit_client_side.a" "$build/libsplit_commons.a" $pcre \
    -lcurl -lz -lpthread -o "$probe"

port=$((20000 + RANDOM % 20000))
server=
trap '[ -z "$server" ] || kill "$server" 2>/dev/null || true' EXIT
for n in "${counts[@]}"; do
    python3 "$here/fake_service.py" "$port" "$n" &
    server=$!
    sleep 1
    echo "=== $n flags"
    "$probe" "http://127.0.0.1:$port" "$n" 5
    kill "$server" 2>/dev/null || true
    wait "$server" 2>/dev/null || true
    server=
done
