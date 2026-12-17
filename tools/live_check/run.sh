#!/usr/bin/env bash
# Builds tools/live_check against a device-profile build of the SDK and runs it.
#
#   tools/live_check/run.sh KEY_FILE MATCHING_KEY MODE [ARG...]
#
# See main.cpp for the modes. Contacts staging by default; SPLIT_LIVE_ENV=prod uses production.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
key_file=${1:?path to a file holding the client-side SDK key}
matching=${2:?matching key (device identity) to evaluate for}
mode=${3:?discover|evaluate|watch|track|negative|soak}
shift 3
build=${LIVE_CHECK_BUILD:-$repo/build-live}
if [ ! -f "$build/CMakeCache.txt" ]; then
    cmake -S "$repo" -B "$build" -DCMAKE_BUILD_TYPE=Release -DSPLIT_DEVICE_PROFILE=ON -DSPLIT_BUILD_TESTS=OFF >/dev/null
fi
cmake --build "$build" --target split_client_side >/dev/null
pcre=$(find "$build" -name 'libpcre2-8.a' | head -1)
exe="$build/live_check"
${CXX:-c++} -std=c++20 -O1 -I"$repo/include" "$here/main.cpp" "$build/libsplit_client_side.a" "$build/libsplit_commons.a" $pcre \
    -lcurl -lz -lpthread -o "$exe"
exec "$exe" "$mode" "$key_file" "$matching" "$@"
