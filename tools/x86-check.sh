#!/usr/bin/env bash
# Runs the Linux test matrix on a native x86-64 machine (an x86-64 Linux box or an Intel Mac with Docker).
# On an arm64 host it refuses to start, unless DOCKER_PLATFORM=linux/amd64 is set to accept emulation. Use a Docker
# that runs amd64 through Rosetta (Colima: `colima start x86 --vm-type vz --vz-rosetta`, then DOCKER_CONTEXT=colima-x86);
# QEMU emulation crashes the compiler at random and hangs tests. Neither can run ThreadSanitizer, so that row is skipped
# when emulating.
#
#   tools/x86-check.sh [LOG_DIR]
#
# Each row calls tools/docker-check.sh and keeps its full output in LOG_DIR (default: ./x86-check-logs). A row that
# fails does not stop the others; the exit status is the number of failed rows. Takes about 30 to 60 minutes.
#
#   GCC 11   C++20  AddressSanitizer + UBSan   the likely device compiler, the CI default
#   GCC 11   C++17  none                       the lowest standard the library supports
#   GCC 13   C++17  none
#   Clang 18 C++17  AddressSanitizer + UBSan
#   Clang 18 C++17  ThreadSanitizer            the parallel Flush and the delivery thread
set -uo pipefail

cd "$(dirname "$0")/.."

arch=$(docker version --format '{{.Server.Arch}}' 2>/dev/null || true)
emulated=
if [ "$arch" != amd64 ]; then
    if [ "${DOCKER_PLATFORM:-}" != linux/amd64 ]; then
        echo "This Docker server is '${arch:-unavailable}', not amd64. Run this on a native x86-64 machine," >&2
        echo "or set DOCKER_PLATFORM=linux/amd64 to accept emulation (no ThreadSanitizer row)." >&2
        exit 2
    fi
    emulated=1
fi

logs=${1:-x86-check-logs}
mkdir -p "$logs"
failed=0
rows=(
    "ubuntu:22.04 20 address gcc"
    "ubuntu:22.04 17 '' gcc"
    "ubuntu:24.04 17 '' gcc"
    "ubuntu:24.04 17 address clang"
    "ubuntu:24.04 17 thread clang"
)
for row in "${rows[@]}"; do
    if [ -n "$emulated" ] && [[ "$row" == *" thread "* ]]; then echo "== $row"; echo "   skipped (emulated)"; continue; fi
    name=$(echo "$row" | tr -d "' " | tr ':' '-')
    log="$logs/$name.log"
    echo "== $row"
    if eval "tools/docker-check.sh $row" >"$log" 2>&1; then
        echo "   pass  ($(grep -E 'tests passed|100%' "$log" | tail -1))"
    else
        echo "   FAIL  (see $log)"
        failed=$((failed + 1))
    fi
done
echo "$failed of ${#rows[@]} rows failed; logs in $logs"
exit "$failed"
