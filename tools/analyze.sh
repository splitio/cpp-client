#!/usr/bin/env bash
# Static analysis in a container: clang-tidy (bugprone, clang-analyzer, performance, selected cert checks)
# and cppcheck over src/ and include/. The repository is mounted read-only; the full reports are written to
# OUT_DIR on the host and a count per check is printed.
#
#   tools/analyze.sh [OUT_DIR [IMAGE]]
#
# Defaults: $HOME/.cache/split-analyze, ubuntu:24.04. Does not fail on findings: it is a report to read, not a
# gate yet.
set -euo pipefail

cd "$(dirname "$0")/.."

OUT="${1:-$HOME/.cache/split-analyze}"
IMAGE="${2:-ubuntu:24.04}"
mkdir -p "$OUT"

docker run --rm --platform "linux/$(docker version --format '{{.Server.Arch}}')" \
    -v "$PWD":/src:ro -v "$OUT":/out "$IMAGE" bash -euo pipefail -c '
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -qq
    apt-get install -y -qq build-essential git ca-certificates ninja-build python3-pip \
        libcurl4-openssl-dev zlib1g-dev clang clang-tidy cppcheck >/dev/null
    PIP_BREAK_SYSTEM_PACKAGES=1 pip3 install -q "cmake>=3.24"
    export CC=clang CXX=clang++
    cmake -S /src -B /build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
        -DSPLIT_BUILD_TESTS=OFF >/dev/null
    cmake --build /build --target split_commons split_server_side split_client_side >/dev/null

    echo "=== clang-tidy"
    CHECKS="-*,bugprone-*,clang-analyzer-*,performance-*,cert-err33-c,cert-err34-c,cert-err52-cpp,cert-err60-cpp"
    CHECKS="$CHECKS,-bugprone-easily-swappable-parameters,-bugprone-narrowing-conversions,-bugprone-implicit-widening-of-multiplication-result"
    CHECKS="$CHECKS,-performance-avoid-endl,-bugprone-unchecked-optional-access"
    : > /out/clang-tidy.txt
    for f in $(cd /src && ls src/*/*.cpp src/*.cpp | grep -v unicode_tables); do
        clang-tidy -p /build --quiet -checks="$CHECKS" --header-filter="^/src/(src|include)/" "/src/$f" 2>/dev/null >> /out/clang-tidy.txt || true
    done
    grep -E "warning:" /out/clang-tidy.txt | grep -E "^/src/(src|include)/" | sort -u > /out/clang-tidy-warnings.txt || true
    echo "clang-tidy warnings in project code: $(wc -l < /out/clang-tidy-warnings.txt)"
    sed -E "s/.*\[([a-zA-Z0-9.,-]+)\]$/\1/" /out/clang-tidy-warnings.txt | sort | uniq -c | sort -rn | head -25

    echo "=== cppcheck"
    cppcheck --enable=warning,performance,portability --inconclusive --std=c++17 --quiet --inline-suppr \
        --suppress=missingIncludeSystem -I /src/include -I /src/src --template="{file}:{line}: {severity}: {message} [{id}]" \
        /src/src /src/include 2> /out/cppcheck.txt || true
    echo "cppcheck findings: $(wc -l < /out/cppcheck.txt)"
    sed -E "s/.*\[([a-zA-Z0-9]+)\]$/\1/" /out/cppcheck.txt | sort | uniq -c | sort -rn | head -15
'
