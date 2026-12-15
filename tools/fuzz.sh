#!/usr/bin/env bash
# Builds the libFuzzer targets with Clang and AddressSanitizer in a container and runs each for a fixed
# time, starting from the seed corpus in tests/fuzz/corpus. The repository is mounted read-only; the
# findings (crash-*, timeout-*, oom-*) and the grown corpus are written to OUT_DIR on the host.
#
#   [TARGETS="http cache"] [JOBS=4] tools/fuzz.sh [SECONDS_PER_TARGET [OUT_DIR [IMAGE]]]
#
# JOBS targets run at the same time (default 1, each fuzzer is single-threaded); the full log of each
# target is kept in OUT_DIR/logs/<target>.log. Defaults: 300 seconds, $HOME/.cache/split-fuzz, ubuntu:24.04. Exits 1 when any target found something.
set -euo pipefail

cd "$(dirname "$0")/.."

SECONDS_PER_TARGET="${1:-300}"
OUT="${2:-$HOME/.cache/split-fuzz}"
IMAGE="${3:-ubuntu:24.04}"
TARGETS="${TARGETS:-api_parsers push definitions matchers evaluator cache http}"
JOBS="${JOBS:-1}"
mkdir -p "$OUT"

docker run --rm --security-opt seccomp=unconfined --platform "linux/$(docker version --format '{{.Server.Arch}}')" \
    -v "$PWD":/src:ro -v "$OUT":/out "$IMAGE" bash -euo pipefail -c "
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -qq
    apt-get install -y -qq build-essential git ca-certificates ninja-build python3-pip \
        libcurl4-openssl-dev zlib1g-dev clang libclang-rt-dev >/dev/null
    PIP_BREAK_SYSTEM_PACKAGES=1 pip3 install -q 'cmake>=3.24'
    export CC=clang CXX=clang++
    cmake -S /src -B /build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DSPLIT_FUZZ=ON \
        -DSPLIT_SANITIZER=address -DSPLIT_BUILD_TESTS=OFF >/dev/null
    cmake --build /build
    mkdir -p /out/logs
    run_one() {
        target=\$1
        mkdir -p /out/corpus/\$target /out/findings/\$target
        /build/fuzz_\$target -max_total_time=$SECONDS_PER_TARGET -timeout=10 -rss_limit_mb=2048 \
            -artifact_prefix=/out/findings/\$target/ /out/corpus/\$target /src/tests/fuzz/corpus/\$target \
            >/out/logs/\$target.log 2>&1 || true
        echo \"=== fuzz_\$target: \$(tail -n 2 /out/logs/\$target.log | tr '\\n' ' ')\"
        if [ -n \"\$(ls -A /out/findings/\$target)\" ]; then echo \"FINDINGS in \$target:\"; ls /out/findings/\$target; return 1; fi
    }
    export -f run_one
    status=0
    printf '%s\\n' $TARGETS | xargs -P $JOBS -I{} bash -c 'run_one {}' || status=1
    exit \$status
"
